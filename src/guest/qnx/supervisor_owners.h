#ifndef VOYEMU_QNX_SUPERVISOR_OWNERS_H
#define VOYEMU_QNX_SUPERVISOR_OWNERS_H
/* The factory sysmgr config that clusterboot generates, rewritten line by line so that sysmgr
 * starts Gauge, Point and Light with the emulator preload, its QGFX switches and the library path
 * of the startup script. The config must have one root, 26 units and one launch of each owner
 * whose three environment entries include LD_LIBRARY_PATH; anything else refuses the whole config.
 * Pure byte transform: the caller owns every file. */
#include "startup_extension.h"
enum {
    QSO_UNITS = 26,
    QSO_OWNERS = 3,
    QSO_LINE = 4096,
    QSO_VALUE = 1024,
    /* A line with its LD_LIBRARY_PATH entry rewritten from an escaped value. */
    QSO_WORK = QSO_LINE + 5 * QSO_VALUE + 64
};
typedef struct {
    unsigned char *bytes;
    QseSize used, capacity;
    int overflow;
} QsoOutput;
typedef struct {
    const char *preload, *library;
    int cluster_ui;
    unsigned roots, root_ends, units, done, seen;
    int in_unit, in_envs, owner, entries, libraries;
} QsoState;
static const char *const qso_owner_names[QSO_OWNERS] = {"gauge", "point", "light"};

static QseSize qso_length(const char *s) {
    QseSize n = 0;

    while (s[n]) {
        ++n;
    }

    return n;
}

/* The first position of needle in the line at or after start, or -1. */
static long qso_find(const unsigned char *line, QseSize n, QseSize start, const char *needle) {
    const QseSize k = qso_length(needle);

    for (QseSize i = start; i + k <= n; ++i) {
        if (qse_equal(line + i, (const unsigned char *)needle, k)) {
            return (long)i;
        }
    }

    return -1;
}

static void qso_put(QsoOutput *out, const unsigned char *bytes, QseSize n) {
    if (n > out->capacity - out->used) {
        out->overflow = 1;

        return;
    }

    for (QseSize i = 0; i < n; ++i) {
        out->bytes[out->used + i] = bytes[i];
    }

    out->used += n;
}

static void qso_text(QsoOutput *out, const char *s) {
    qso_put(out, (const unsigned char *)s, qso_length(s));
}

/* XML text escaping of a value taken from the environment. */
static void qso_escaped(QsoOutput *out, const char *s) {
    for (; *s; ++s) {
        if (*s == '&') {
            qso_text(out, "&amp;");
        } else if (*s == '<') {
            qso_text(out, "&lt;");
        } else if (*s == '>') {
            qso_text(out, "&gt;");
        } else {
            qso_put(out, (const unsigned char *)s, 1);
        }
    }
}

/* The QGFX switches of one owner in launch order; Gauge adds the Kanzi observer on request. */
static unsigned qso_switches(int owner, int cluster_ui, const char *const **out) {
    static const char *const gauge[] = {"CLUSTER_UI=1", "WHEEL_RELAY=0",         "MCU_RELAY=0",
                                        "DLT_TAIL=1",   "THEME_REQUEST_ENTRY=1", "MCD_TRACE=1",
                                        "GL_BATCH=1",   "UNIFORM_PREFETCH=1",    "LANGUAGE_RELAY=1",
                                        "THEME_RELAY=1"};
    static const char *const light[] = {"MCD_TRACE=1", "MCD_OBSERVE=1"};

    if (owner == 2) {
        *out = light;

        return 2;
    }

    if (owner == 1) {
        *out = gauge + 5;

        return 5;
    }

    *out = gauge + !cluster_ui;

    return cluster_ui ? 10 : 9;
}

/* The owner a launch line names: the word after its last /bin/ up to the next tag. */
static int qso_owner(const unsigned char *line, QseSize n) {
    long last = -1;

    for (long at = 0; (at = qso_find(line, n, (QseSize)at, "/bin/")) >= 0; ++at) {
        last = at;
    }

    const QseSize start = (QseSize)last + 5;
    QseSize end = start;

    while (end < n && line[end] != '<') {
        ++end;
    }

    for (int i = 0; i < QSO_OWNERS; ++i) {
        const QseSize k = qso_length(qso_owner_names[i]);

        if (end - start == k &&
            qse_equal(line + start, (const unsigned char *)qso_owner_names[i], k)) {
            return i;
        }
    }

    return -1;
}

/* One line without its line feed in a buffer of QSO_WORK bytes; the rules run in order on the
 * line as the earlier rules left it. 0 refuses the config. */
static int qso_line(QsoState *s, unsigned char *line, QseSize n, QsoOutput *out) {
    if (qso_find(line, n, 0, "<clsboot_root>") >= 0) {
        ++s->roots;
    }

    if (qso_find(line, n, 0, "<action_exec>") >= 0) {
        if (s->in_unit) {
            return 0;
        }

        s->in_unit = 1;
        ++s->units;
        s->owner = -1;
    }

    for (int i = 0; i < QSO_OWNERS; ++i) {
        char arg[32] = "<arg>/usr/bin/";
        QsoOutput name = {(unsigned char *)arg, 14, sizeof(arg) - 1, 0};
        qso_text(&name, qso_owner_names[i]);
        qso_text(&name, "</arg>");
        arg[name.used] = 0;

        if (qso_find(line, n, 0, arg) >= 0) {
            const int owner = qso_owner(line, n);

            /* Each owner launches once, from its own unit. */
            if (owner < 0 || s->owner >= 0 || (s->seen & (1U << owner))) {
                return 0;
            }

            s->seen |= 1U << owner;
            s->owner = owner;
            break;
        }
    }

    const char *const *list = 0;
    const unsigned count = s->owner >= 0 ? qso_switches(s->owner, s->cluster_ui, &list) : 0;

    if (s->owner >= 0 && qso_find(line, n, 0, "<m_envs nums=\"3\">") >= 0) {
        if (s->in_envs) {
            return 0;
        }

        /* The three original entries, the switches and LD_PRELOAD. */
        const unsigned entries = count + 4;
        const QseSize at = (QseSize)qso_find(line, n, 0, "nums=\"3\"") + 6;

        if (entries >= 10) {
            for (QseSize i = n; i > at; --i) {
                line[i] = line[i - 1];
            }

            line[at] = (unsigned char)('0' + entries / 10);
            line[at + 1] = (unsigned char)('0' + entries % 10);
            ++n;
        } else {
            line[at] = (unsigned char)('0' + entries);
        }

        s->in_envs = 1;
        s->entries = 0;
        s->libraries = 0;
    }

    if (s->owner >= 0 && s->in_envs && qso_find(line, n, 0, "<env>") >= 0) {
        const long qgfx = qso_find(line, n, 0, "<env>QGFX_");

        ++s->entries;

        if (qso_find(line, n, 0, "<env>LD_PRELOAD=") >= 0 ||
            (qgfx >= 0 && qso_find(line, n, (QseSize)qgfx, "=") >= 0)) {
            return 0;
        }

        if (qso_find(line, n, 0, "<env>LD_LIBRARY_PATH=") >= 0) {
            /* The line keeps what precedes its first entry and ends with the new one. */
            QsoOutput rewritten = {line, (QseSize)qso_find(line, n, 0, "<env>"), QSO_WORK, 0};
            qso_text(&rewritten, "<env>LD_LIBRARY_PATH=");
            qso_escaped(&rewritten, s->library);
            qso_text(&rewritten, "</env>");

            if (rewritten.overflow) {
                return 0;
            }

            n = rewritten.used;
            ++s->libraries;
        }
    }

    if (s->owner >= 0 && s->in_envs && qso_find(line, n, 0, "<exp/>") >= 0) {
        if (s->entries != 3 || s->libraries != 1) {
            return 0;
        }

        for (unsigned i = 0; i < count; ++i) {
            qso_text(out, "      <env>QGFX_");
            qso_text(out, list[i]);
            qso_text(out, "</env>\n");
        }

        qso_text(out, "      <env>LD_PRELOAD=");
        qso_escaped(out, s->preload);
        qso_text(out, "</env>\n");
        s->in_envs = 0;
        ++s->done;
    }

    if (qso_find(line, n, 0, "</action_exec>") >= 0) {
        if (!s->in_unit || s->in_envs) {
            return 0;
        }

        s->in_unit = 0;
        s->owner = -1;
    }

    if (qso_find(line, n, 0, "</clsboot_root>") >= 0) {
        ++s->root_ends;
    }

    qso_put(out, line, n);
    qso_text(out, "\n");

    return 1;
}

/* A value the startup script hands over: bounded, one line, and no escapes. */
static int qso_value(const char *s) {
    if (!s || qso_length(s) > QSO_VALUE) {
        return 0;
    }

    for (; *s; ++s) {
        if (*s == '\\' || *s == '\n') {
            return 0;
        }
    }

    return 1;
}

/* Writes the rewritten config to out and returns its length, or 0 for a refused config. */
static QseSize qso_transform(const unsigned char *in, QseSize n, const char *preload,
                             const char *library, int cluster_ui, unsigned char *out,
                             QseSize capacity) {
    QsoState s = {preload, library, cluster_ui, 0, 0, 0, 0, 0, 0, 0, -1, 0, 0};
    QsoOutput output = {out, 0, capacity, 0};
    unsigned char line[QSO_WORK];
    QseSize at = 0;

    if (!qso_value(preload) || !qso_value(library)) {
        return 0;
    }

    while (at < n) {
        QseSize length = 0;

        while (at + length < n && in[at + length] != '\n') {
            if (!in[at + length] || length >= QSO_LINE) {
                return 0;
            }

            line[length] = in[at + length];
            ++length;
        }

        at += length + 1;

        if (!qso_line(&s, line, length, &output) || output.overflow) {
            return 0;
        }
    }

    if (s.roots != 1 || s.root_ends != 1 || s.in_unit || s.units != QSO_UNITS ||
        s.done != QSO_OWNERS || s.seen != 7U) {
        return 0;
    }

    return output.used;
}

#endif
