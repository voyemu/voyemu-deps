/* Host test of the owner launches that the front library writes into the factory sysmgr config:
 * the rewrite of each owner, the refusals, and the file handling over in-memory file mocks. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "line %d failed: %s\n", __LINE__, #x);                                 \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
/* In-memory files at the two paths of the helper; a step can be made to fail. */
enum {
    FAIL_NONE,
    FAIL_OPEN_SOURCE,
    FAIL_READ,
    FAIL_UNLINK,
    FAIL_CREATE,
    FAIL_CHMOD,
    FAIL_WRITE,
    FAIL_SHORT_WRITE,
    FAIL_SYNC,
    FAIL_CLOSE,
    FAIL_RENAME,
    FAIL_MALLOC
};
#define QSC_CREATE (1 | 0400 | 02000 | 010000 | 020000)
typedef struct {
    const char *path;
    char *bytes;
    size_t size;
    int exists;
    unsigned mode;
} MockFile;
static MockFile files[2] = {{"/log/clsboot/boot_cfg.xml", 0, 0, 0, 0},
                            {"/log/clsboot/owner.xml", 0, 0, 0, 0}};
static int failure, error, open_fd = -1, open_file = -1, interrupted;
static size_t read_at;
static char diagnostics[512];

static MockFile *mock_file(const char *path) {
    for (int i = 0; i < 2; ++i) {
        if (!strcmp(files[i].path, path)) {
            return &files[i];
        }
    }

    CHECK(!"unexpected path");

    return 0;
}

static void mock_set(MockFile *file, const char *bytes, size_t size) {
    free(file->bytes);
    file->bytes = malloc(size + 1);
    CHECK(file->bytes);
    memcpy(file->bytes, bytes, size);
    file->size = size;
    file->exists = 1;
}

static int *qse_errno(void) {
    return &error;
}

static void *qse_malloc(unsigned long size) {
    return failure == FAIL_MALLOC ? 0 : malloc(size);
}

static void qse_free(void *pointer) {
    free(pointer);
}

static int qse_open(const char *path, int flags, ...) {
    MockFile *file = mock_file(path);

    CHECK(open_fd < 0);

    if (flags == (010000 | 020000)) {
        if (failure == FAIL_OPEN_SOURCE || !file->exists) {
            error = 2;

            return -1;
        }

        read_at = 0;
    } else {
        va_list args;
        va_start(args, flags);
        const unsigned mode = va_arg(args, unsigned);
        va_end(args);
        /* Exclusive, no-follow creation of the temporary file only. */
        CHECK(flags == QSC_CREATE && file == &files[1] && mode == 0644);

        if (failure == FAIL_CREATE || file->exists) {
            error = file->exists ? 17 : 5;

            return -1;
        }

        mock_set(file, "", 0);
        file->mode = 0;
    }

    open_file = (int)(file - files);
    open_fd = 7;

    return open_fd;
}

static long qse_read(int fd, void *out, unsigned long size) {
    CHECK(fd == open_fd && open_file == 0);

    if (failure == FAIL_READ) {
        error = 5;

        return -1;
    }

    /* One interrupted read, then short reads of at most 5 bytes. */
    if (!interrupted) {
        interrupted = 1;
        error = 4;

        return -1;
    }

    size_t n = files[0].size - read_at;
    n = n < size ? n : size;
    n = n < 5 ? n : 5;
    memcpy(out, files[0].bytes + read_at, n);
    read_at += n;

    return (long)n;
}

static long qse_write(int fd, const void *bytes, unsigned long size) {
    if (fd == 2) {
        strncat(diagnostics, (const char *)bytes, sizeof(diagnostics) - strlen(diagnostics) - 1);

        return (long)size;
    }

    CHECK(fd == open_fd && open_file == 1);

    if (failure == FAIL_WRITE) {
        error = 28;

        return -1;
    }

    if (failure == FAIL_SHORT_WRITE) {
        return 0;
    }

    MockFile *file = &files[1];
    size = size < 7 ? size : 7;
    char *grown = realloc(file->bytes, file->size + size + 1);
    CHECK(grown);
    file->bytes = grown;
    memcpy(file->bytes + file->size, bytes, size);
    file->size += size;

    return (long)size;
}

static int qse_fsync(int fd) {
    CHECK(fd == open_fd && open_file == 1);

    return failure == FAIL_SYNC ? (error = 5, -1) : 0;
}

static int qse_close(int fd) {
    CHECK(fd == open_fd);
    const int file = open_file;
    open_fd = -1;
    open_file = -1;

    return failure == FAIL_CLOSE && file == 1 ? (error = 5, -1) : 0;
}

static int qsc_fchmod(int fd, unsigned mode) {
    CHECK(fd == open_fd && open_file == 1);

    if (failure == FAIL_CHMOD) {
        error = 1;

        return -1;
    }

    files[1].mode = mode;

    return 0;
}

static int qsc_unlink(const char *path) {
    MockFile *file = mock_file(path);

    CHECK(file == &files[1]);

    if (failure == FAIL_UNLINK) {
        error = 13;

        return -1;
    }

    if (!file->exists) {
        error = 2;

        return -1;
    }

    file->exists = 0;

    return 0;
}

static int qsc_rename(const char *from, const char *to) {
    CHECK(mock_file(from) == &files[1] && mock_file(to) == &files[0] && files[1].exists);

    if (failure == FAIL_RENAME) {
        error = 18;

        return -1;
    }

    mock_set(&files[0], files[1].bytes, files[1].size);
    files[0].mode = files[1].mode;
    files[1].exists = 0;

    return 0;
}

static const char *environment[3][2];

static char *qse_getenv(const char *key) {
    for (int i = 0; i < 3; ++i) {
        if (environment[i][0] && !strcmp(environment[i][0], key)) {
            return (char *)environment[i][1];
        }
    }

    return 0;
}

static int qse_snprintf(char *out, unsigned long size, const char *format, ...) {
    va_list args;

    va_start(args, format);
    const int n = vsnprintf(out, size, format, args);
    va_end(args);

    return n;
}

#include "supervisor_owners.c"

/* A factory config as clusterboot writes it: 26 units, Light, Point and Gauge at 12, 13, 14. */
typedef struct {
    char text[32768];
    size_t used;
} Text;

static void add(Text *t, const char *format, ...) {
    va_list args;

    va_start(args, format);
    const int n = vsnprintf(t->text + t->used, sizeof(t->text) - t->used, format, args);
    va_end(args);
    CHECK(n >= 0 && (size_t)n < sizeof(t->text) - t->used);
    t->used += (size_t)n;
}

static const char *owner_of(int unit) {
    return unit == 12 ? "light" : unit == 13 ? "point" : unit == 14 ? "gauge" : 0;
}

/* The generated config, or with rewritten set the config sysmgr must receive. */
static void config(Text *t, int rewritten, int cluster_ui, const char *library_xml,
                   const char *preload_xml) {
    static const char *const gauge[] = {
            "WHEEL_RELAY=0",         "MCU_RELAY=0",      "DLT_TAIL=1",
            "THEME_REQUEST_ENTRY=1", "MCD_TRACE=1",      "GL_BATCH=1",
            "UNIFORM_PREFETCH=1",    "LANGUAGE_RELAY=1", "THEME_RELAY=1"};

    t->used = 0;
    add(t, "<?xml version=\"1.0\"?>\n<clsboot_root>\n  <action_execs nums=\"26\">\n");

    for (int i = 0; i < 26; ++i) {
        const char *owner = owner_of(i);
        char name[16];
        snprintf(name, sizeof(name), "unit%d", i);
        const int changed = rewritten && owner;
        unsigned switches = 0;
        const char *list[10];

        if (changed && !strcmp(owner, "light")) {
            list[switches++] = "MCD_TRACE=1";
            list[switches++] = "MCD_OBSERVE=1";
        } else if (changed && !strcmp(owner, "point")) {
            for (int k = 4; k < 9; ++k) {
                list[switches++] = gauge[k];
            }
        } else if (changed) {
            if (cluster_ui) {
                list[switches++] = "CLUSTER_UI=1";
            }

            for (int k = 0; k < 9; ++k) {
                list[switches++] = gauge[k];
            }
        }

        add(t,
            "    <action_exec>\n      <m_args nums=\"2\"><arg>/usr/bin/%s</arg>"
            "<arg>-config=/usr/share/theme/application_%s.cfg</arg></m_args>\n",
            owner ? owner : name, owner ? owner : name);
        add(t, "      <m_envs nums=\"%u\">\n      <env>TMPDIR=/data</env>\n",
            changed ? switches + 4 : 3);
        add(t,
            changed ? "      <env>LD_LIBRARY_PATH=%s</env>\n"
                    : "      <env>LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib</env>%s\n",
            changed ? library_xml : "");
        add(t, "      <env>XDG_RUNTIME_DIR=/run/user/0</env>\n\n");

        for (unsigned k = 0; k < switches; ++k) {
            add(t, "      <env>QGFX_%s</env>\n", list[k]);
        }

        if (changed) {
            add(t, "      <env>LD_PRELOAD=%s</env>\n", preload_xml);
        }

        add(t,
            "        <exp/>\n      </m_envs>\n      <m_readyFile>%s.pid</m_readyFile>\n"
            "    </action_exec>\n",
            owner ? owner : name);
    }

    add(t, "  </action_execs>\n</clsboot_root>\n");
}

static const char preload[] = "extension&a:<b>:/proc/boot/bin/Snapdragon.rgb",
                  preload_xml[] = "extension&amp;a:&lt;b&gt;:/proc/boot/bin/Snapdragon.rgb",
                  library[] = "/lib64:/proc/boot/lib64:/usr/lib",
                  library_xml[] = "/lib64:/proc/boot/lib64:"
                                  "/usr/lib";
static unsigned char output[65536];

static QseSize transform(const char *in, size_t n, int cluster_ui) {
    return qso_transform((const unsigned char *)in, n, preload, library, cluster_ui, output,
                         sizeof(output));
}

/* Replaces the first occurrence of from in the factory config, or appends when from is empty. */
static size_t edited(Text *t, const char *from, const char *to) {
    config(t, 0, 0, "", "");

    if (!*from) {
        add(t, "%s", to);

        return t->used;
    }

    char *at = strstr(t->text, from);
    CHECK(at);
    const size_t a = strlen(from), b = strlen(to);
    memmove(at + b, at + a, t->used - (size_t)(at - t->text) - a + 1);

    for (size_t i = 0; i < b; ++i) {
        at[i] = to[i];
    }

    t->used = t->used - a + b;

    return t->used;
}

static void rewrites(void) {
    Text in, expected;

    for (int cluster_ui = 0; cluster_ui < 2; ++cluster_ui) {
        config(&in, 0, 0, "", "");
        config(&expected, 1, cluster_ui, library_xml, preload_xml);
        const QseSize n = transform(in.text, in.used, cluster_ui);
        CHECK(n == expected.used && !memcmp(output, expected.text, n));
    }

    /* A last line without its line feed gains one; a config without it still has one root. */
    config(&in, 0, 0, "", "");
    config(&expected, 1, 0, library_xml, preload_xml);
    CHECK(transform(in.text, in.used - 1, 0) == expected.used);

    /* The library and the preload are escaped once each for XML. */
    CHECK(qso_transform((const unsigned char *)in.text, in.used, "a>b", "c&d", 0, output,
                        sizeof(output)));
    CHECK(strstr((const char *)output, "<env>LD_PRELOAD=a&gt;b</env>") &&
          strstr((const char *)output, "<env>LD_LIBRARY_PATH=c&amp;d</env>"));
}

static void refusals(void) {
    Text t;
    static const char *const edits[][2] = {
            {"<arg>/usr/bin/unit0</arg>", "<arg>/usr/bin/gauge</arg>"},  /* a second Gauge */
            {"<arg>/usr/bin/light</arg>", "<arg>/usr/bin/unit12</arg>"}, /* no Light */
            {"<env>XDG_RUNTIME_DIR=/run/user/0</env>\n\n        <exp/>\n      </m_envs>\n"
             "      <m_readyFile>gauge",
             "<env>QGFX_MCD_TRACE=1</env>\n\n        <exp/>\n      </m_envs>\n"
             "      <m_readyFile>gauge"}, /* an existing switch */
            {"<env>XDG_RUNTIME_DIR=/run/user/0</env>\n\n        <exp/>\n      </m_envs>\n"
             "      <m_readyFile>point",
             "<env>LD_PRELOAD=/x.so</env>\n\n        <exp/>\n      </m_envs>\n"
             "      <m_readyFile>point"}, /* an existing preload */
            {"<env>LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib</env>\n"
             "      <env>XDG_RUNTIME_DIR=/run/user/0</env>\n\n        <exp/>\n      </m_envs>\n"
             "      <m_readyFile>light",
             "<env>PATH=/bin</env>\n      <env>XDG_RUNTIME_DIR=/run/user/0</env>\n\n"
             "        <exp/>\n      </m_envs>\n      <m_readyFile>light"}, /* no library */
            {"<m_readyFile>unit3.pid</m_readyFile>\n    </action_exec>\n",
             "<m_readyFile>unit3.pid</m_readyFile>\n"}, /* an unterminated unit */
            {"  </action_execs>\n", "  </action_execs>\n</clsboot_root>\n"}, /* two roots */
            {"    <action_exec>\n      <m_args nums=\"2\"><arg>/usr/bin/unit25</arg>"
             "<arg>-config=/usr/share/theme/application_unit25.cfg</arg></m_args>\n",
             "    <action_exec>\n      <m_args nums=\"2\"><arg>/usr/bin/unit25</arg>"
             "<arg>-config=/usr/share/theme/application_unit25.cfg</arg></m_args>\n"},
            {"<arg>/usr/bin/gauge</arg>", "<arg>/usr/bin/gauge</arg><arg>/bin/sh</arg>"},
            {"<m_envs nums=\"3\">\n      <env>TMPDIR=/data</env>\n"
             "      <env>LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib</env>\n"
             "      <env>XDG_RUNTIME_DIR=/run/user/0</env>\n\n        <exp/>\n      </m_envs>\n"
             "      <m_readyFile>point",
             "<m_envs nums=\"4\">\n      <env>TMPDIR=/data</env>\n"
             "      <env>LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib</env>\n"
             "      <env>XDG_RUNTIME_DIR=/run/user/0</env>\n\n        <exp/>\n      </m_envs>\n"
             "      <m_readyFile>point"}, /* another entry count */
            {"<clsboot_root>\n", "\n"},   /* no root */
    };

    for (size_t i = 0; i < sizeof(edits) / sizeof(edits[0]); ++i) {
        const size_t n = edited(&t, edits[i][0], edits[i][1]);
        /* The unchanged edit keeps the config valid, a control for the edit helper. */
        CHECK(!transform(t.text, n, 0) == (i != 7));
    }

    /* An extra unit, an empty config and a NUL byte. */
    CHECK(!transform(t.text, edited(&t, "", "    <action_exec>\n    </action_exec>\n"), 0));
    CHECK(!transform(t.text, 0, 0));
    edited(&t, "TMPDIR", "TMP\001DIR");
    *strchr(t.text, '\001') = 0;
    CHECK(!transform(t.text, t.used, 0));
    /* Values with an escape or without a value, and an output that does not fit. */
    config(&t, 0, 0, "", "");
    CHECK(transform(t.text, t.used, 0));
    CHECK(!qso_transform((const unsigned char *)t.text, t.used, "a\\nb", library, 0, output,
                         sizeof(output)));
    CHECK(!qso_transform((const unsigned char *)t.text, t.used, preload, 0, 0, output,
                         sizeof(output)));
    CHECK(!qso_transform((const unsigned char *)t.text, t.used, preload, library, 0, output,
                         t.used));
    /* A line longer than QSO_LINE. */
    memset(t.text + t.used, 'x', QSO_LINE + 1);
    CHECK(!transform(t.text, t.used + QSO_LINE + 1, 0));
}

static int install(int fail, int cluster_ui) {
    Text in;

    config(&in, 0, 0, "", "");
    mock_set(&files[0], in.text, in.used);
    files[0].mode = 0666;
    files[1].exists = fail == FAIL_UNLINK || fail == FAIL_CREATE;
    failure = fail;
    interrupted = 0;
    diagnostics[0] = 0;
    environment[0][0] = "LD_LIBRARY_PATH";
    environment[0][1] = library;
    environment[1][0] = "VOYEMU_SUPERVISOR_PRELOAD";
    environment[1][1] = preload;
    environment[2][0] = "VOYEMU_SUPERVISOR_CLUSTER_UI";
    environment[2][1] = cluster_ui ? "1" : 0;
    const int rc = qso_start();
    CHECK(open_fd < 0);

    return rc;
}

static void installs(void) {
    Text in, expected;

    for (int cluster_ui = 0; cluster_ui < 2; ++cluster_ui) {
        CHECK(install(FAIL_NONE, cluster_ui) == 0 && !files[1].exists && !diagnostics[0]);
        config(&expected, 1, cluster_ui, library_xml, preload_xml);
        CHECK(files[0].size == expected.used &&
              !memcmp(files[0].bytes, expected.text, expected.used) && files[0].mode == 0644);
    }

    /* A stale temporary file is replaced. */
    files[1].exists = 1;
    config(&in, 0, 0, "", "");
    mock_set(&files[0], in.text, in.used);
    failure = FAIL_NONE;
    CHECK(qso_start() == 0 && !files[1].exists);

    static const struct {
        int fail, rc;
        const char *step;
    } cases[] = {{FAIL_OPEN_SOURCE, 125, "read"},  {FAIL_READ, 125, "read"},
                 {FAIL_UNLINK, 125, "create"},     {FAIL_CREATE, 125, "create"},
                 {FAIL_CHMOD, 125, "write"},       {FAIL_WRITE, 125, "write"},
                 {FAIL_SHORT_WRITE, 125, "write"}, {FAIL_SYNC, 125, "write"},
                 {FAIL_CLOSE, 125, "close"},       {FAIL_RENAME, 125, "rename"},
                 {FAIL_MALLOC, 125, "allocate"}};

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char marker[64];
        snprintf(marker, sizeof(marker), "QSTORE FAIL supervisor-owners step=%s ", cases[i].step);
        CHECK(install(cases[i].fail, 0) == cases[i].rc && strstr(diagnostics, marker));
        /* The generated config stays as clusterboot wrote it; no temporary file is left. */
        config(&in, 0, 0, "", "");
        CHECK(files[0].size == in.used && !memcmp(files[0].bytes, in.text, in.used));
        CHECK(!files[1].exists || cases[i].fail == FAIL_UNLINK || cases[i].fail == FAIL_CREATE);
    }

    /* A refused config is reported and left in place for the abort of the startup script. */
    config(&in, 0, 0, "", "");
    in.text[strstr(in.text, "<arg>/usr/bin/gauge") - in.text + 14] = 'G';
    mock_set(&files[0], in.text, in.used);
    failure = FAIL_NONE;
    files[1].exists = 0;
    CHECK(qso_start() == 1 && strstr(diagnostics, "step=transform") && !files[1].exists);
    environment[2][1] = "yes";
    CHECK(qso_start() == 125);
}

int main(void) {
    rewrites();
    refusals();
    installs();
    puts("QNX supervisor owners: rewrite, refusals and file handling PASS");

    return 0;
}
