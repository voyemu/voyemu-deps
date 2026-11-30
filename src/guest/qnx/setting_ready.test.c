#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*Callback)(void);
typedef struct {
    Callback change, loaded, log;
} OemCallbacks;

static OemCallbacks registered;
static void *(*worker)(void *);
static int allow_observation = 1;
static int native_result;
static int inline_load;
static unsigned init_calls, forwarded_loads, publications;
static const char *expected_name;

static void loaded(void) {
    assert(publications == 0);
    ++forwarded_loads;
}

static void changed(void) {}

static void logged(void) {}

static int native_initialize(void *callbacks, const char *name) {
    assert(!strcmp(name, expected_name));
    registered = *(OemCallbacks *)callbacks;
    ++init_calls;

    if (inline_load && registered.loaded) {
        registered.loaded();
        assert(!worker && !publications);
    }

    return native_result;
}

void *fixture_dlopen(const char *path, int mode) {
    assert(!strcmp(path, "/lib64/libsettingpers.so.0") && mode == 2);

    return &registered;
}

void *fixture_dlsym(void *library, const char *symbol) {
    assert(library == &registered && !strcmp(symbol, "libsettingpers_initialize"));

    return (void *)native_initialize;
}

char *fixture_getenv(const char *key) {
    return allow_observation && !strcmp(key, "VOYEMU_QNX_SETTING_READY") ? "1" : NULL;
}

int fixture_getpid(void) {
    return 17;
}

int fixture_pthread_create(int *thread, const void *attributes, void *(*entry)(void *),
                           void *argument) {
    assert(!worker && !attributes && !argument);
    assert(init_calls == 1);

    worker = entry;
    *thread = 23;

    return 0;
}

int fixture_pthread_detach(int thread) {
    assert(thread == 23);

    return 0;
}

int fixture_usleep(unsigned micros) {
    assert(micros > 0);

    return 1;
}

static void fixture_emit(const char *line) {
    assert(forwarded_loads == 1);
    assert(!strcmp(line, "QIP SETTING OEM-LOADED pid=17\n"));
    ++publications;
}

static void copy(void *destination, const void *source, unsigned bytes) {
    memcpy(destination, source, bytes);
}

#define QGFX_SETTING_READY 1
#define dlopen fixture_dlopen
#define dlsym fixture_dlsym
#define getenv fixture_getenv
#define getpid fixture_getpid
#define pthread_create fixture_pthread_create
#define pthread_detach fixture_pthread_detach
#define usleep fixture_usleep
#define emit fixture_emit
#include "setting_trace.c"

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *scenario = argv[1];
    OemCallbacks original = {changed, loaded, logged};
    allow_observation = strcmp(scenario, "disabled") != 0;
    expected_name = !strcmp(scenario, "foreign") ? "other" : "mset";
    const int untouched = !allow_observation || strcmp(expected_name, "mset") != 0;
    const int missing = !strcmp(scenario, "missing");

    inline_load = !strcmp(scenario, "inline") || !strcmp(scenario, "rejected");
    native_result = !strcmp(scenario, "rejected") ? 7 : 0;

    if (missing) {
        original.loaded = NULL;
    }

    assert(libsettingpers_initialize(&original, expected_name) == native_result);
    assert(init_calls == 1);
    assert(registered.change == changed && registered.log == logged);

    if (untouched || missing) {
        assert(registered.loaded == original.loaded && !worker && !publications);

        return 0;
    }

    assert(registered.loaded != original.loaded);
    assert(forwarded_loads == (unsigned)inline_load && !publications);

    if (native_result) {
        assert(!worker);

        return 0;
    }

    assert(worker);

    if (!strcmp(scenario, "delayed")) {
        registered.loaded();
    }

    worker(NULL);
    assert(publications == (unsigned)(strcmp(scenario, "never") != 0));

    if (publications) {
        worker(NULL);
        assert(publications == 1);
    }

    return 0;
}
