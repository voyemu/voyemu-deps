/* Installs the owner launches into the factory sysmgr config that clusterboot just generated.
 * The startup script runs this after `clusterboot -b gen` and before the migration of the legacy
 * config; the rewritten config replaces the generated one by rename, so sysmgr reads either the
 * complete rewrite or nothing, and a refused config fails the startup. Uses the descriptors and
 * QNX open flags declared by startup_extension.c and supervisor_config.c. */
#include "supervisor_owners.h"
enum {
    QSO_MAX_CONFIG = 1048576,
    /* Three launches gain at most ten switches and a preload each. */
    QSO_GROWTH = 3 * (10 * 48 + 5 * QSO_VALUE + 64)
};

static void qso_diagnostic(const char *step) {
    char line[96];
    int n = qse_snprintf(line, sizeof(line), "QSTORE FAIL supervisor-owners step=%s errno=%d\n",
                         step, *qse_errno());

    if (n > 0 && (QseSize)n < sizeof(line)) {
        qse_write(2, line, (QseSize)n);
    }
}

static int qso_read(const char *path, unsigned char *bytes, QseSize *length) {
    int fd = qse_open(path, 010000 | 020000), failed = 0;
    QseSize used = 0;

    if (fd < 0) {
        return -1;
    }

    for (;;) {
        long n = qse_read(fd, bytes + used, QSO_MAX_CONFIG + 1 - used);

        if (n < 0 && *qse_errno() == 4) {
            continue;
        }

        if (n <= 0 || (QseSize)n > QSO_MAX_CONFIG + 1 - used) {
            failed = n != 0;
            break;
        }

        used += (QseSize)n;

        if (used > QSO_MAX_CONFIG) {
            failed = 1;
            break;
        }
    }

    if (qse_close(fd) || failed) {
        return -1;
    }

    *length = used;

    return 0;
}

static int qso_write(int fd, const unsigned char *bytes, QseSize length) {
    QseSize at = 0;

    while (at < length) {
        long n = qse_write(fd, bytes + at, length - at);

        if (n < 0 && *qse_errno() == 4) {
            continue;
        }

        if (n <= 0 || (QseSize)n > length - at) {
            return -1;
        }

        at += (QseSize)n;
    }

    return 0;
}

/* 0 installed, 1 refused config, 125 failed I/O; temporary is removed unless installed. */
static int qso_install(const char *source, const char *temporary, const char *preload,
                       const char *library, int cluster_ui) {
    unsigned char *in = qse_malloc(QSO_MAX_CONFIG + 1),
                  *out = qse_malloc(QSO_MAX_CONFIG + QSO_GROWTH);
    QseSize length = 0, rewritten = 0;
    int rc = 125, fd = -1, created = 0, closed = 0;
    const char *step = "allocate";

    if (!in || !out) {
        goto done;
    }

    step = "read";

    if (qso_read(source, in, &length)) {
        goto done;
    }

    rewritten = qso_transform(in, length, preload, library, cluster_ui, out,
                              QSO_MAX_CONFIG + QSO_GROWTH);

    if (!rewritten) {
        step = "transform";
        rc = 1;
        goto done;
    }

    step = "create";

    if (qsc_unlink(temporary) && *qse_errno() != 2) {
        goto done;
    }

    fd = qse_open(temporary, QSC_CREATE, 0644);

    if (fd < 0) {
        goto done;
    }

    created = 1;
    step = "write";

    if (qsc_fchmod(fd, 0644) || qso_write(fd, out, rewritten) || qse_fsync(fd)) {
        goto done;
    }

    step = "close";
    closed = qse_close(fd);
    fd = -1;

    if (closed) {
        goto done;
    }

    step = "rename";

    if (!qsc_rename(temporary, source)) {
        rc = 0;
    }

done:

    if (fd >= 0) {
        qse_close(fd);
    }

    if (rc) {
        qso_diagnostic(step);

        if (created) {
            qsc_unlink(temporary);
        }
    }

    if (in) {
        qse_free(in);
    }

    if (out) {
        qse_free(out);
    }

    return rc;
}

/* The startup script passes its render preload and, for the Kanzi observer, the Gauge switch. */
static int qso_start(void) {
    const char *library = qse_getenv("LD_LIBRARY_PATH"),
               *cluster_ui = qse_getenv("VOYEMU_SUPERVISOR_CLUSTER_UI");

    if (cluster_ui && (cluster_ui[0] != '1' || cluster_ui[1])) {
        return 125;
    }

    return qso_install("/log/clsboot/boot_cfg.xml", "/log/clsboot/owner.xml",
                       qse_getenv("VOYEMU_SUPERVISOR_PRELOAD"), library ? library : "",
                       cluster_ui != 0);
}
