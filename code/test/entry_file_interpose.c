// Deterministic filesystem substitutions at the open boundary, isolated to the
// test process and the exact path selected by the Python fixture.
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int select_path(const char *path) {
    static int used = 0;
    const char *target = getenv("MADO_TEST_ENTRY_PATH");
    if (!target || strcmp(path, target) != 0 || used)
        return 0;

    used = 1;
    return 1;
}

static int before_open(const char *path, int selected) {
    if (!selected)
        return 1;

    const char *mode = getenv("MADO_TEST_ENTRY_MODE");
    if (strcmp(mode, "denied") == 0) {
        errno = EACCES;
        return 0;
    }
    if (strcmp(mode, "fifo") == 0) {
        if (unlink(path) != 0 || mkfifo(path, 0600) != 0)
            abort();
    } else if (strcmp(mode, "directory") == 0) {
        if (unlink(path) != 0 || mkdir(path, 0700) != 0)
            abort();
    } else if (strcmp(mode, "missing") == 0) {
        if (unlink(path) != 0)
            abort();
    }
    return 1;
}

static void after_open(const char *path, int selected, int opened) {
    if (!selected || !opened)
        return;

    const char *mode = getenv("MADO_TEST_ENTRY_MODE");
    if (strcmp(mode, "replace") == 0) {
        if (rename(getenv("MADO_TEST_ENTRY_REPLACEMENT"), path) != 0)
            abort();
    } else if (strcmp(mode, "unlink") == 0) {
        if (unlink(path) != 0)
            abort();
    }
}

static int test_open(const char *path, int flags, mode_t mode) {
#ifdef __APPLE__
    int (*real_open)(const char *, int, ...) = open;
#else
    int (*real_open)(const char *, int, ...) = dlsym(RTLD_NEXT, "open");
#endif
    const int selected = select_path(path);
    if (!before_open(path, selected))
        return -1;
    const int descriptor = real_open(path, flags, mode);
    after_open(path, selected, descriptor >= 0);
    return descriptor;
}

static FILE *test_fopen(const char *path, const char *mode) {
#ifdef __APPLE__
    FILE *(*real_fopen)(const char *, const char *) = fopen;
#else
    FILE *(*real_fopen)(const char *, const char *) = dlsym(RTLD_NEXT, "fopen");
#endif
    const int selected = select_path(path);
    if (!before_open(path, selected))
        return NULL;
    FILE *file = real_fopen(path, mode);
    after_open(path, selected, file != NULL);
    return file;
}

#ifdef __APPLE__
static int interposed_open(const char *path, int flags, ...) {
#else
int open(const char *path, int flags, ...) {
#endif
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = (mode_t)va_arg(args, int);
        va_end(args);
    }
    return test_open(path, flags, mode);
}

#ifdef __APPLE__
__attribute__((used, section("__DATA,__interpose"))) static const struct {
    const void *replacement;
    const void *original;
} INTERPOSITIONS[] = {
    {(const void *)interposed_open, (const void *)open},
    {(const void *)test_fopen, (const void *)fopen},
};
#else
FILE *fopen(const char *path, const char *mode) {
    return test_fopen(path, mode);
}
#endif
