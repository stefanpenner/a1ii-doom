/*
 * w_file_a1m2.c — Strictly Read-Only PrFILE2 + POSIX WAD I/O Backend for Sony A1 II 4.00
 *
 * Compiled in place of upstream w_file.c / w_file_stdc.c so third_party/doomgeneric/
 * remains 100% unmodified upstream.
 *
 * Safety invariants:
 *   - SD/CFexpress cards (PrFILE2 A:/ and B:/) are opened ONLY with A1M2_FSYS_OPEN_RDONLY (0x1).
 *   - POSIX paths are opened ONLY with O_RDONLY and read via pread().
 *   - Linker wraps for M_FileExists / M_MakeDirectory / M_WriteFile ensure Doom recognizes
 *     PrFILE2 WAD paths while never writing to flash or SD/CFexpress storage.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "a1m2_400_addrs.h"
#include "a1m2_wad.h"
#include "doomtype.h"
#include "w_file.h"
#include "z_zone.h"

/* ============================================================================
 * 1. Dynamic Resolution of Sony libInfraFsys.so (PrFILE2) Read-Only Symbols
 * ============================================================================ */

typedef int32_t (*fsys_open_fn_t)(const char *path, void **handle_out, uint32_t flags);
typedef int32_t (*fsys_read_fn_t)(void *handle, void *buf, int32_t size);
typedef int32_t (*fsys_seek_fn_t)(void *handle, int64_t offset, int32_t whence, uint64_t *new_pos_out);
typedef int32_t (*fsys_close_fn_t)(void *handle);

static pthread_once_t  g_fsys_once = PTHREAD_ONCE_INIT;
static fsys_open_fn_t  g_fsys_open  = NULL;
static fsys_read_fn_t  g_fsys_read  = NULL;
static fsys_seek_fn_t  g_fsys_seek  = NULL;
static fsys_close_fn_t g_fsys_close = NULL;

static void resolve_fsys_syms(void)
{
    g_fsys_open  = (fsys_open_fn_t)dlsym(NULL, A1M2_SYM_FSYS_OPEN);
    g_fsys_read  = (fsys_read_fn_t)dlsym(NULL, A1M2_SYM_FSYS_READ);
    g_fsys_seek  = (fsys_seek_fn_t)dlsym(NULL, A1M2_SYM_FSYS_SEEK);
    g_fsys_close = (fsys_close_fn_t)dlsym(NULL, A1M2_SYM_FSYS_CLOSE);
}

static int ensure_fsys_ready(void)
{
    pthread_once(&g_fsys_once, resolve_fsys_syms);
    return (g_fsys_open != NULL &&
            g_fsys_read != NULL &&
            g_fsys_seek != NULL &&
            g_fsys_close != NULL);
}

int a1m2_wad_is_prfile_path(const char *path)
{
    if (path == NULL) {
        return 0;
    }
    char d = path[0];
    if ((d == 'A' || d == 'a' || d == 'B' || d == 'b') &&
        path[1] == ':' &&
        (path[2] == '/' || path[2] == '\\')) {
        return 1;
    }
    return 0;
}

/* ============================================================================
 * 2. PrFILE2 Read-Only wad_file_class_t
 * ============================================================================ */

typedef struct {
    wad_file_t      wad;
    void           *handle;
    pthread_mutex_t lock;
} a1m2_prfile_wad_t;

static wad_file_class_t a1m2_prfile_wad_class;

static wad_file_t *prfile_open_file(char *path)
{
    if (!a1m2_wad_is_prfile_path(path) || !ensure_fsys_ready()) {
        return NULL;
    }

    void *handle = NULL;
    int32_t rc = g_fsys_open(path, &handle, A1M2_FSYS_OPEN_RDONLY);
    if (rc != 0 || handle == NULL) {
        return NULL;
    }

    uint64_t end_pos = 0;
    if (g_fsys_seek(handle, 0, A1M2_FSYS_SEEK_END, &end_pos) != 0 || end_pos < 12U) {
        g_fsys_close(handle);
        return NULL;
    }
    (void)g_fsys_seek(handle, 0, A1M2_FSYS_SEEK_SET, NULL);

    a1m2_prfile_wad_t *wf = (a1m2_prfile_wad_t *)Z_Malloc(sizeof(*wf), PU_STATIC, 0);
    wf->wad.file_class = &a1m2_prfile_wad_class;
    wf->wad.mapped = NULL;
    wf->wad.length = (unsigned int)end_pos;
    wf->handle = handle;
    pthread_mutex_init(&wf->lock, NULL);

    return &wf->wad;
}

static void prfile_close_file(wad_file_t *wad)
{
    a1m2_prfile_wad_t *wf = (a1m2_prfile_wad_t *)wad;
    if (wf == NULL) {
        return;
    }
    pthread_mutex_lock(&wf->lock);
    if (wf->handle != NULL && g_fsys_close != NULL) {
        g_fsys_close(wf->handle);
        wf->handle = NULL;
    }
    pthread_mutex_unlock(&wf->lock);
    pthread_mutex_destroy(&wf->lock);
    Z_Free(wf);
}

static size_t prfile_read(wad_file_t *wad, unsigned int offset,
                          void *buffer, size_t buffer_len)
{
    a1m2_prfile_wad_t *wf = (a1m2_prfile_wad_t *)wad;
    if (wf == NULL || wf->handle == NULL || buffer == NULL || buffer_len == 0) {
        return 0;
    }

    pthread_mutex_lock(&wf->lock);
    if (g_fsys_seek(wf->handle, (int64_t)offset, A1M2_FSYS_SEEK_SET, NULL) != 0) {
        pthread_mutex_unlock(&wf->lock);
        return 0;
    }

    uint8_t *dst = (uint8_t *)buffer;
    size_t total = 0;
    while (total < buffer_len) {
        size_t rem = buffer_len - total;
        int32_t chunk = (rem > (256U * 1024U)) ? (int32_t)(256U * 1024U) : (int32_t)rem;
        int32_t got = g_fsys_read(wf->handle, dst + total, chunk);
        if (got <= 0) {
            break;
        }
        total += (size_t)got;
    }
    pthread_mutex_unlock(&wf->lock);
    return total;
}

static wad_file_class_t a1m2_prfile_wad_class = {
    prfile_open_file,
    prfile_close_file,
    prfile_read,
};

/* ============================================================================
 * 3. POSIX Read-Only (O_RDONLY + pread) wad_file_class_t
 * ============================================================================ */

typedef struct {
    wad_file_t wad;
    int        fd;
} a1m2_posix_wad_t;

static wad_file_class_t a1m2_posix_wad_class;

static wad_file_t *posix_open_file(char *path)
{
    if (path == NULL || a1m2_wad_is_prfile_path(path)) {
        return NULL;
    }

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return NULL;
    }

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 12) {
        close(fd);
        return NULL;
    }

    a1m2_posix_wad_t *wf = (a1m2_posix_wad_t *)Z_Malloc(sizeof(*wf), PU_STATIC, 0);
    wf->wad.file_class = &a1m2_posix_wad_class;
    wf->wad.mapped = NULL;
    wf->wad.length = (unsigned int)st.st_size;
    wf->fd = fd;

    return &wf->wad;
}

static void posix_close_file(wad_file_t *wad)
{
    a1m2_posix_wad_t *wf = (a1m2_posix_wad_t *)wad;
    if (wf == NULL) {
        return;
    }
    if (wf->fd >= 0) {
        close(wf->fd);
        wf->fd = -1;
    }
    Z_Free(wf);
}

static size_t posix_read(wad_file_t *wad, unsigned int offset,
                         void *buffer, size_t buffer_len)
{
    a1m2_posix_wad_t *wf = (a1m2_posix_wad_t *)wad;
    if (wf == NULL || wf->fd < 0 || buffer == NULL || buffer_len == 0) {
        return 0;
    }

    uint8_t *dst = (uint8_t *)buffer;
    size_t total = 0;
    while (total < buffer_len) {
        ssize_t got = pread(wf->fd, dst + total, buffer_len - total,
                            (off_t)offset + (off_t)total);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (got == 0) {
            break;
        }
        total += (size_t)got;
    }
    return total;
}

static wad_file_class_t a1m2_posix_wad_class = {
    posix_open_file,
    posix_close_file,
    posix_read,
};

/* ============================================================================
 * 4. Standard doomgeneric w_file.h Entry Points
 * ============================================================================ */

wad_file_t *W_OpenFile(char *path)
{
    if (path == NULL) {
        return NULL;
    }
    if (a1m2_wad_is_prfile_path(path)) {
        return a1m2_prfile_wad_class.OpenFile(path);
    }
    return a1m2_posix_wad_class.OpenFile(path);
}

void W_CloseFile(wad_file_t *wad)
{
    if (wad != NULL && wad->file_class != NULL && wad->file_class->CloseFile != NULL) {
        wad->file_class->CloseFile(wad);
    }
}

size_t W_Read(wad_file_t *wad, unsigned int offset,
              void *buffer, size_t buffer_len)
{
    if (wad == NULL || wad->file_class == NULL || wad->file_class->Read == NULL) {
        return 0;
    }
    return wad->file_class->Read(wad, offset, buffer, buffer_len);
}

/* ============================================================================
 * 5. Read-Only WAD Probe & Locator
 * ============================================================================ */

int a1m2_wad_probe_readonly(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return 0;
    }

    if (a1m2_wad_is_prfile_path(path)) {
        if (!ensure_fsys_ready()) {
            return 0;
        }
        void *handle = NULL;
        if (g_fsys_open(path, &handle, A1M2_FSYS_OPEN_RDONLY) != 0 || handle == NULL) {
            return 0;
        }
        uint64_t end_pos = 0;
        int ok = (g_fsys_seek(handle, 0, A1M2_FSYS_SEEK_END, &end_pos) == 0 && end_pos >= 12U);
        g_fsys_close(handle);
        return ok ? 1 : 0;
    }

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    struct stat st;
    int ok = (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 12);
    close(fd);
    return ok ? 1 : 0;
}

int a1m2_wad_locate(char *out_path, size_t cap)
{
    static const char *const candidates[] = {
        "A:/DOOM/FREEDOOM1.WAD",
        "A:/DOOM/DOOM1.WAD",
        "A:/FREEDOOM1.WAD",
        "A:/DOOM1.WAD",
        "B:/DOOM/FREEDOOM1.WAD",
        "B:/DOOM/DOOM1.WAD",
        "B:/FREEDOOM1.WAD",
        "B:/DOOM1.WAD",
        "/tmp_wbshd/freedoom1.wad",
        "/tmp_wbshd/doom1.wad",
    };

    if (out_path == NULL || cap == 0) {
        return 0;
    }
    out_path[0] = '\0';

    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        if (a1m2_wad_probe_readonly(candidates[i])) {
            size_t len = strlen(candidates[i]);
            if (len + 1 > cap) {
                continue;
            }
            memcpy(out_path, candidates[i], len + 1);
            return 1;
        }
    }
    return 0;
}

/* ============================================================================
 * 6. Linker-Wrapped Safety Guards (RAM-Disk-Only Writes + PrFILE2 FileExists)
 * ============================================================================ */

static int path_is_ramdisk(const char *path)
{
    static const char pfx[] = A1M2_RAMDISK_WBSHD "/";
    return (path != NULL && strncmp(path, pfx, sizeof(pfx) - 1) == 0);
}

extern boolean __real_M_FileExists(char *filename);
boolean __wrap_M_FileExists(char *filename)
{
    if (a1m2_wad_is_prfile_path(filename)) {
        return a1m2_wad_probe_readonly(filename) ? true : false;
    }
    return __real_M_FileExists(filename);
}

extern void __real_M_MakeDirectory(char *path);
void __wrap_M_MakeDirectory(char *path)
{
    if (!path_is_ramdisk(path)) {
        return; /* Never create directories on flash or SD card */
    }
    __real_M_MakeDirectory(path);
}

extern boolean __real_M_WriteFile(char *name, void *source, int length);
boolean __wrap_M_WriteFile(char *name, void *source, int length)
{
    if (!path_is_ramdisk(name)) {
        return false; /* Strictly forbid writes outside /tmp_wbshd/ */
    }
    return __real_M_WriteFile(name, source, length);
}
