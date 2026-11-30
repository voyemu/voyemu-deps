/* The A9 carrier includes startup_extension.c before this file. Reuse its QNX libc ABI. */
/* NOLINTBEGIN(modernize-use-nullptr): C source also included by the POSIX test. */
#ifdef QGFX_NATIVE_MCU_NV_TEST
typedef struct stat QnvStat;
#define QNV_FIELD(s, name) ((s).st_##name)
#define qnv_open open
#define qnv_stat lstat
#define qnv_fstat fstat
#define qnv_read read
#define qnv_write write
#define qnv_close close
#define qnv_sync fsync
#define qnv_unlink unlink
#define qnv_pid getpid
#define qnv_uid geteuid
#define qnv_format snprintf
#define QNV_ERRNO errno
#define QNV_READ (O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK)
#define QNV_DIR O_DIRECTORY
#define QNV_CREATE (O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC)
#define QNV_PARENT "voyemu-mcu"
#else
typedef QseStat QnvStat;
#define QNV_FIELD(s, name) ((s).name)
#define qnv_open qse_open
#define qnv_stat qse_lstat
#define qnv_fstat qse_fstat
#define qnv_read qse_read
#define qnv_write qse_write
#define qnv_close qse_close
#define qnv_sync qse_fsync
#define qnv_rename qsc_rename
#define qnv_unlink qsc_unlink
#define qnv_pid qsc_getpid
#define qnv_uid qsc_geteuid
#define qnv_format qse_snprintf
#define QNV_ERRNO (*qse_errno())
#define QNV_READ (QSC_READ | 0200)
#define QNV_DIR QSC_DIRECTORY
#define QNV_CREATE QSC_CREATE
#define QNV_PARENT "/var/voyemu-mcu"
#endif
static const char qnv_file[] = QNV_PARENT "/settings.bin";

static int qnv_parent(QnvStat *parent) {
    const int fd = qnv_open(QNV_PARENT, QNV_READ | QNV_DIR);

    if (fd < 0) {
        return -1;
    }

    int trusted = !qnv_fstat(fd, parent) && (QNV_FIELD(*parent, mode) & 0170000) == 0040000 &&
                  QNV_FIELD(*parent, uid) == qnv_uid() &&
                  (QNV_FIELD(*parent, mode) & 07777) == 0700;
#ifndef QGFX_NATIVE_MCU_NV_TEST
    QscStatvfs fs;
    trusted = trusted && !qsc_filesystem(fd, &fs);
#endif

    if (!trusted) {
        qnv_close(fd);

        return -1;
    }

    return fd;
}

static int qnv_regular(const QnvStat *file, const QnvStat *parent) {
    return (QNV_FIELD(*file, mode) & 0170000) == 0100000 &&
           QNV_FIELD(*file, uid) == QNV_FIELD(*parent, uid) && QNV_FIELD(*file, nlink) == 1 &&
           QNV_FIELD(*file, dev) == QNV_FIELD(*parent, dev) && !(QNV_FIELD(*file, mode) & 07022);
}

static int qnv_transfer(int fd, unsigned char *out, const unsigned char *in, unsigned count) {
    unsigned at = 0;

    for (unsigned attempt = 0; attempt < 32 && at < count; ++attempt) {
        const long n = out ? qnv_read(fd, out + at, count - at)
                           : qnv_write(fd, in + at, count - at);

        if (n < 0 && QNV_ERRNO == 4) {
            continue;
        }

        if (n <= 0 || (unsigned long)n > count - at) {
            return -1;
        }

        at += (unsigned)n;
    }

    return at == count ? 0 : -1;
}

/* 1 is a valid page, 0 is a clean machine, -1 is unverified state. */
static int qnv_load(unsigned char *data) {
    QnvStat parent, file;
    const int directory = qnv_parent(&parent);

    if (directory < 0) {
        return -1;
    }

    const int fd = qnv_open(qnv_file, QNV_READ);
    int result = fd < 0 && QNV_ERRNO == 2 ? 0 : -1;

    if (fd >= 0) {
        if (!qnv_fstat(fd, &file) && qnv_regular(&file, &parent) && QNV_FIELD(file, size) == 10 &&
            !qnv_transfer(fd, data, 0, 10) && native_mcu_valid(data)) {
            result = 1;
        }

        if (qnv_close(fd)) {
            result = -1;
        }
    }

    return qnv_close(directory) ? -1 : result;
}

static int qnv_store(const unsigned char *data) {
    QnvStat parent, file;
    const int directory = qnv_parent(&parent);

    if (directory < 0) {
        return -1;
    }

    int result = -1, fd = -1, owned = 0;
    char temp[96];

    if (qnv_stat(qnv_file, &file) ? QNV_ERRNO != 2 : !qnv_regular(&file, &parent)) {
        goto done;
    }

    for (unsigned i = 0; i < 16; ++i) {
        const int n = qnv_format(temp, sizeof(temp), QNV_PARENT "/.settings-%d-%u", qnv_pid(), i);

        if (n <= 0 || (unsigned)n >= sizeof(temp)) {
            goto done;
        }

        fd = qnv_open(temp, QNV_CREATE, 0600);

        if (fd >= 0 || QNV_ERRNO != 17) {
            break;
        }
    }

    if (fd < 0) {
        goto done;
    }

    owned = 1;

    if (qnv_fstat(fd, &file) || !qnv_regular(&file, &parent) || QNV_FIELD(file, size) ||
        qnv_transfer(fd, 0, data, 10) || qnv_sync(fd)) {
        goto done;
    }

    result = qnv_close(fd);
    fd = -1;

    if (!result) {
        result = qnv_rename(temp, qnv_file);

        if (!result) {
            owned = 0;
            result = qnv_sync(directory);
        }
    }

done:

    if (fd >= 0) {
        qnv_close(fd);
    }

    if (owned) {
        qnv_unlink(temp);
    }

    if (qnv_close(directory)) {
        result = -1;
    }

    return result;
}

/* NOLINTEND(modernize-use-nullptr) */
