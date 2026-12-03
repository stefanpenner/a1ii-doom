/*
 * doomgeneric_a1m2.c — Sony A1 II (ILCE-1M2) Firmware 4.00 RAM-Only DOOM Runtime
 *
 * Staged ONLY over USB into RAM disk (/tmp_wbshd/doom_a1m2.so) and loaded into im.elf
 * via dlopen() by libJit_a1m2_doom_install.so.
 *
 * Exported C ABI:
 *   int  a1m2_doom_init(a1m2_doom_ctrl_t *ctrl);
 *   int  a1m2_doom_on_input_event(uint32_t event_id);
 *   void a1m2_doom_shutdown(void);
 *
 * Safety invariants:
 *   - NEVER calls real exit() on the Doom thread (-Wl,--wrap=exit -> siglongjmp to error banner).
 *   - NEVER spawns subshells (-Wl,--wrap=system -> returns -1).
 *   - NEVER writes to flash or SD/CFexpress cards (WADs read-only via PrFILE2/POSIX).
 *   - Verifies libObj.so guard words before invoking internal FBRM swap offsets; falls back
 *     gracefully to exported-only GRM front-buffer lock, then /dev/fb0 mmap.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "a1m2_400_addrs.h"
#include "a1m2_doom_shared.h"
#include "a1m2_wad.h"
#include "doomgeneric.h"
#include "doomkeys.h"

#define A1M2_EXPORT __attribute__((visibility("default")))

/* ============================================================================
 * 1. Display Backend (GRM Swap -> GRM Exported-Only Direct -> /dev/fb0 -> None)
 * ============================================================================ */

typedef int32_t (*grm_void_fn_t)(void);
typedef int32_t (*grm_get_bmp_fn_t)(void **bmp_out);
typedef int32_t (*grm_swap_fn_t)(void *a, void *b, void *c, const a1m2_bmp_rect_t *dirty);
typedef int32_t (*grm_bmp_get_rect_fn_t)(void *bmp, a1m2_bmp_rect_t **rect_out);
typedef int32_t (*grm_bmp_get_fmt_fn_t)(void *bmp, uint32_t *fmt_out);
typedef int32_t (*grm_bmp_get_rowpx_fn_t)(void *bmp, int16_t *stride_out);
typedef int32_t (*grm_bmp_wlock_fn_t)(void *bmp, int32_t timeout_ms, void **ptr_out);
typedef int32_t (*grm_bmp_wunlock_fn_t)(void *bmp);

typedef enum {
    DISP_NONE = 0,
    DISP_GRM_SWAP = 1,
    DISP_GRM_DIRECT = 2,
    DISP_FBDEV = 3,
} disp_mode_t;

typedef struct {
    disp_mode_t            mode;
    /* Exported GRM symbols */
    grm_get_bmp_fn_t       screen_get_on_bmp;
    grm_void_fn_t          fbrm_lock_swap;
    grm_void_fn_t          fbrm_unlock_swap;
    grm_bmp_get_rect_fn_t  bmp_get_rect;
    grm_bmp_get_fmt_fn_t   bmp_get_fmt;
    grm_bmp_get_rowpx_fn_t bmp_get_rowpx;
    grm_bmp_wlock_fn_t     bmp_write_lock;
    grm_bmp_wunlock_fn_t   bmp_write_unlock;
    /* Guard-verified internal libObj.so FBRM swap offsets */
    grm_void_fn_t          fbrm_prepare_rendering;
    grm_get_bmp_fn_t       screen_get_off_bmp;
    grm_void_fn_t          fbrm_prepare_swap;
    grm_swap_fn_t          fbrm_swap;
    grm_void_fn_t          fbrm_cancel_swap;
    /* /dev/fb0 fallback */
    int                    fb_fd;
    void                  *fb_map;
    size_t                 fb_map_len;
    uint32_t               fb_w;
    uint32_t               fb_h;
    uint32_t               fb_bpp;
    uint32_t               fb_line_len;
} a1m2_disp_t;

static a1m2_disp_t g_disp;

static int verify_libobj_guards(uintptr_t base)
{
    if (base == 0 || (base & 0xFFFU) != 0) {
        return 0;
    }
    const volatile uint32_t *p;
    p = (const volatile uint32_t *)(base + A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_ON_BMP);
    if (p[0] != A1M2_GUARD_LIBOBJ_GET_ON_BMP_0 || p[1] != A1M2_GUARD_LIBOBJ_GET_ON_BMP_1) {
        return 0;
    }
    p = (const volatile uint32_t *)(base + A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_OFF_BMP);
    if (p[0] != A1M2_GUARD_LIBOBJ_GET_OFF_BMP_0) {
        return 0;
    }
    p = (const volatile uint32_t *)(base + A1M2_LIBOBJ_OFF_GRM_PREPARE_RENDERING);
    if (p[0] != A1M2_GUARD_LIBOBJ_PREPARE_RENDER_0 || p[1] != A1M2_GUARD_LIBOBJ_PREPARE_RENDER_1) {
        return 0;
    }
    p = (const volatile uint32_t *)(base + A1M2_LIBOBJ_OFF_GRM_PREPARE_SWAP);
    if (p[0] != A1M2_GUARD_LIBOBJ_PREPARE_SWAP_0 || p[1] != A1M2_GUARD_LIBOBJ_PREPARE_SWAP_1) {
        return 0;
    }
    p = (const volatile uint32_t *)(base + A1M2_LIBOBJ_OFF_GRM_SWAP);
    if (p[0] != A1M2_GUARD_LIBOBJ_SWAP_0 || p[1] != A1M2_GUARD_LIBOBJ_SWAP_1) {
        return 0;
    }
    return 1;
}

static void disp_init(const a1m2_doom_ctrl_t *ctrl)
{
    memset(&g_disp, 0, sizeof(g_disp));
    g_disp.fb_fd = -1;
    g_disp.mode = DISP_NONE;

    g_disp.screen_get_on_bmp = (grm_get_bmp_fn_t)dlsym(NULL, A1M2_SYM_GRM_SCREEN_GET_ON_BMP);
    g_disp.fbrm_lock_swap    = (grm_void_fn_t)dlsym(NULL, A1M2_SYM_GRM_FBRM_LOCK_SWAP);
    g_disp.fbrm_unlock_swap  = (grm_void_fn_t)dlsym(NULL, A1M2_SYM_GRM_FBRM_UNLOCK_SWAP);
    g_disp.bmp_get_rect      = (grm_bmp_get_rect_fn_t)dlsym(NULL, A1M2_SYM_GRM_BMP_GET_RECT);
    g_disp.bmp_get_fmt       = (grm_bmp_get_fmt_fn_t)dlsym(NULL, A1M2_SYM_GRM_BMP_GET_FORMAT);
    g_disp.bmp_get_rowpx     = (grm_bmp_get_rowpx_fn_t)dlsym(NULL, A1M2_SYM_GRM_BMP_GET_ROW_PIXELS);
    g_disp.bmp_write_lock    = (grm_bmp_wlock_fn_t)dlsym(NULL, A1M2_SYM_GRM_BMP_WRITE_LOCK);
    g_disp.bmp_write_unlock  = (grm_bmp_wunlock_fn_t)dlsym(NULL, A1M2_SYM_GRM_BMP_WRITE_UNLOCK);

    if (g_disp.screen_get_on_bmp && g_disp.bmp_write_lock && g_disp.bmp_write_unlock) {
        uintptr_t libobj_base = 0;
        if (ctrl && ctrl->libobj_base != 0) {
            libobj_base = (uintptr_t)ctrl->libobj_base;
        } else {
            uintptr_t fn_addr = (uintptr_t)g_disp.screen_get_on_bmp;
            if (fn_addr > A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_ON_BMP) {
                libobj_base = fn_addr - A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_ON_BMP;
            }
        }

        if (verify_libobj_guards(libobj_base)) {
            g_disp.fbrm_prepare_rendering = (grm_void_fn_t)(libobj_base + A1M2_LIBOBJ_OFF_GRM_PREPARE_RENDERING);
            g_disp.screen_get_off_bmp     = (grm_get_bmp_fn_t)(libobj_base + A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_OFF_BMP);
            g_disp.fbrm_prepare_swap      = (grm_void_fn_t)(libobj_base + A1M2_LIBOBJ_OFF_GRM_PREPARE_SWAP);
            g_disp.fbrm_swap              = (grm_swap_fn_t)(libobj_base + A1M2_LIBOBJ_OFF_GRM_SWAP);
            g_disp.fbrm_cancel_swap       = (grm_void_fn_t)(libobj_base + A1M2_LIBOBJ_OFF_GRM_CANCEL_SWAP);
            g_disp.mode = DISP_GRM_SWAP;
            return;
        }

        if (g_disp.fbrm_lock_swap && g_disp.fbrm_unlock_swap) {
            g_disp.mode = DISP_GRM_DIRECT;
            return;
        }
    }

    /* Fallback: Linux /dev/fb0 mmap */
    int fd = open("/dev/fb0", O_RDWR);
    if (fd >= 0) {
        struct fb_var_screeninfo vinfo;
        struct fb_fix_screeninfo finfo;
        memset(&vinfo, 0, sizeof(vinfo));
        memset(&finfo, 0, sizeof(finfo));
        if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) == 0 &&
            ioctl(fd, FBIOGET_FSCREENINFO, &finfo) == 0 &&
            finfo.smem_len > 0 && vinfo.xres > 0 && vinfo.yres > 0) {
            void *map = mmap(NULL, finfo.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (map != MAP_FAILED) {
                g_disp.fb_fd       = fd;
                g_disp.fb_map      = map;
                g_disp.fb_map_len  = finfo.smem_len;
                g_disp.fb_w        = vinfo.xres;
                g_disp.fb_h        = vinfo.yres;
                g_disp.fb_bpp      = vinfo.bits_per_pixel;
                g_disp.fb_line_len = finfo.line_length ? finfo.line_length : (vinfo.xres * (vinfo.bits_per_pixel / 8U));
                g_disp.mode        = DISP_FBDEV;
                return;
            }
        }
        close(fd);
    }
}

static void disp_shutdown(void)
{
    if (g_disp.fb_map && g_disp.fb_map != MAP_FAILED) {
        munmap(g_disp.fb_map, g_disp.fb_map_len);
        g_disp.fb_map = NULL;
    }
    if (g_disp.fb_fd >= 0) {
        close(g_disp.fb_fd);
        g_disp.fb_fd = -1;
    }
    g_disp.mode = DISP_NONE;
}

static void query_bmp_geom(void *bmp, uint32_t *fmt_out, uint32_t *stride_out)
{
    uint32_t fmt = A1M2_GRM_FMT_ABGR8888_32;
    uint32_t stride = A1M2_OSD_WIDTH;
    if (g_disp.bmp_get_fmt) {
        uint32_t f = 0;
        if (g_disp.bmp_get_fmt(bmp, &f) == 0 &&
            (f == A1M2_GRM_FMT_ABGR4444_16 || f == A1M2_GRM_FMT_ABGR8888_32)) {
            fmt = f;
        }
    }
    if (g_disp.bmp_get_rowpx) {
        int16_t rp = 0;
        if (g_disp.bmp_get_rowpx(bmp, &rp) == 0 && rp >= (int16_t)A1M2_OSD_WIDTH && rp <= 2048) {
            stride = (uint32_t)rp;
        }
    }
    *fmt_out = fmt;
    *stride_out = stride;
}

static void disp_present_doom_frame(const uint32_t *src320x200, uint32_t frame_count,
                                    uint32_t fps_x10, int active_weapon)
{
    if (src320x200 == NULL || g_disp.mode == DISP_NONE) {
        return;
    }

    if (g_disp.mode == DISP_GRM_SWAP) {
        if (g_disp.fbrm_prepare_rendering() != 0) {
            return;
        }
        void *bmp = NULL;
        if (g_disp.screen_get_off_bmp(&bmp) != 0 || bmp == NULL) {
            if (g_disp.fbrm_cancel_swap) g_disp.fbrm_cancel_swap();
            return;
        }
        uint32_t fmt = A1M2_GRM_FMT_ABGR8888_32, stride = A1M2_OSD_WIDTH;
        query_bmp_geom(bmp, &fmt, &stride);

        void *vaddr = NULL;
        if (g_disp.bmp_write_lock(bmp, A1M2_GRM_LOCK_WAIT_FOREVER, &vaddr) == 0 && vaddr != NULL) {
            if (fmt == A1M2_GRM_FMT_ABGR4444_16) {
                a1m2_blit_640x480_grm_fmt1((uint16_t *)vaddr, stride, src320x200,
                                           frame_count, fps_x10, active_weapon);
            } else {
                a1m2_blit_640x480_grm_fmt2((uint32_t *)vaddr, stride, src320x200,
                                           frame_count, fps_x10, active_weapon);
            }
            g_disp.bmp_write_unlock(bmp);
            g_disp.fbrm_prepare_swap();
            a1m2_bmp_rect_t dirty = { 0, 0, (int16_t)A1M2_OSD_WIDTH, (int16_t)A1M2_OSD_HEIGHT };
            g_disp.fbrm_swap(NULL, NULL, NULL, &dirty);
        } else {
            if (g_disp.fbrm_cancel_swap) g_disp.fbrm_cancel_swap();
        }
        return;
    }

    if (g_disp.mode == DISP_GRM_DIRECT) {
        if (g_disp.fbrm_lock_swap() != 0) {
            return;
        }
        void *bmp = NULL;
        if (g_disp.screen_get_on_bmp(&bmp) == 0 && bmp != NULL) {
            uint32_t fmt = A1M2_GRM_FMT_ABGR8888_32, stride = A1M2_OSD_WIDTH;
            query_bmp_geom(bmp, &fmt, &stride);
            void *vaddr = NULL;
            if (g_disp.bmp_write_lock(bmp, A1M2_GRM_LOCK_WAIT_FOREVER, &vaddr) == 0 && vaddr != NULL) {
                if (fmt == A1M2_GRM_FMT_ABGR4444_16) {
                    a1m2_blit_640x480_grm_fmt1((uint16_t *)vaddr, stride, src320x200,
                                               frame_count, fps_x10, active_weapon);
                } else {
                    a1m2_blit_640x480_grm_fmt2((uint32_t *)vaddr, stride, src320x200,
                                               frame_count, fps_x10, active_weapon);
                }
                g_disp.bmp_write_unlock(bmp);
            }
        }
        g_disp.fbrm_unlock_swap();
        return;
    }

    if (g_disp.mode == DISP_FBDEV && g_disp.fb_map != NULL && g_disp.fb_bpp == 32) {
        uint32_t *fb = (uint32_t *)g_disp.fb_map;
        uint32_t row_px = g_disp.fb_line_len / 4U;
        if (g_disp.fb_w == A1M2_LCD_PHYS_WIDTH && g_disp.fb_h == A1M2_LCD_PHYS_HEIGHT &&
            row_px == A1M2_LCD_PHYS_WIDTH) {
            a1m2_blit_1024x682_xrgb8888(fb, src320x200, frame_count, fps_x10, active_weapon);
        } else if (g_disp.fb_w >= A1M2_OSD_WIDTH && g_disp.fb_h >= A1M2_OSD_HEIGHT) {
            a1m2_blit_640x480_grm_fmt2(fb, row_px, src320x200, frame_count, fps_x10, active_weapon);
        } else if (g_disp.fb_w >= A1M2_DOOM_SRC_W && g_disp.fb_h >= A1M2_DOOM_SRC_H) {
            for (uint32_t y = 0; y < A1M2_DOOM_SRC_H; y++) {
                const uint32_t *srow = src320x200 + (size_t)y * A1M2_DOOM_SRC_W;
                uint32_t *drow = fb + (size_t)y * row_px;
                for (uint32_t x = 0; x < A1M2_DOOM_SRC_W; x++) {
                    drow[x] = srow[x] | 0xFF000000U;
                }
            }
        }
    }
}

static void disp_present_banner(const char *title, const char *line1, const char *line2)
{
    if (g_disp.mode == DISP_GRM_SWAP) {
        if (g_disp.fbrm_prepare_rendering() != 0) {
            return;
        }
        void *bmp = NULL;
        if (g_disp.screen_get_off_bmp(&bmp) != 0 || bmp == NULL) {
            if (g_disp.fbrm_cancel_swap) g_disp.fbrm_cancel_swap();
            return;
        }
        uint32_t fmt = A1M2_GRM_FMT_ABGR8888_32, stride = A1M2_OSD_WIDTH;
        query_bmp_geom(bmp, &fmt, &stride);
        void *vaddr = NULL;
        if (g_disp.bmp_write_lock(bmp, A1M2_GRM_LOCK_WAIT_FOREVER, &vaddr) == 0 && vaddr != NULL) {
            if (fmt == A1M2_GRM_FMT_ABGR4444_16) {
                a1m2_draw_banner_640x480_grm_fmt1((uint16_t *)vaddr, stride, title, line1, line2);
            } else {
                a1m2_draw_banner_640x480_grm_fmt2((uint32_t *)vaddr, stride, title, line1, line2);
            }
            g_disp.bmp_write_unlock(bmp);
            g_disp.fbrm_prepare_swap();
            a1m2_bmp_rect_t dirty = { 0, 0, (int16_t)A1M2_OSD_WIDTH, (int16_t)A1M2_OSD_HEIGHT };
            g_disp.fbrm_swap(NULL, NULL, NULL, &dirty);
        } else {
            if (g_disp.fbrm_cancel_swap) g_disp.fbrm_cancel_swap();
        }
        return;
    }

    if (g_disp.mode == DISP_GRM_DIRECT) {
        if (g_disp.fbrm_lock_swap() != 0) {
            return;
        }
        void *bmp = NULL;
        if (g_disp.screen_get_on_bmp(&bmp) == 0 && bmp != NULL) {
            uint32_t fmt = A1M2_GRM_FMT_ABGR8888_32, stride = A1M2_OSD_WIDTH;
            query_bmp_geom(bmp, &fmt, &stride);
            void *vaddr = NULL;
            if (g_disp.bmp_write_lock(bmp, A1M2_GRM_LOCK_WAIT_FOREVER, &vaddr) == 0 && vaddr != NULL) {
                if (fmt == A1M2_GRM_FMT_ABGR4444_16) {
                    a1m2_draw_banner_640x480_grm_fmt1((uint16_t *)vaddr, stride, title, line1, line2);
                } else {
                    a1m2_draw_banner_640x480_grm_fmt2((uint32_t *)vaddr, stride, title, line1, line2);
                }
                g_disp.bmp_write_unlock(bmp);
            }
        }
        g_disp.fbrm_unlock_swap();
        return;
    }

    if (g_disp.mode == DISP_FBDEV && g_disp.fb_map != NULL && g_disp.fb_bpp == 32 &&
        g_disp.fb_w >= A1M2_OSD_WIDTH && g_disp.fb_h >= A1M2_OSD_HEIGHT) {
        a1m2_draw_banner_640x480_grm_fmt2((uint32_t *)g_disp.fb_map, g_disp.fb_line_len / 4U,
                                          title, line1, line2);
    }
}

/* ============================================================================
 * 2. Runtime State, Input Synchronization & Safe exit() Trap
 * ============================================================================ */

static a1m2_doom_ctrl_t  *g_ctrl = NULL;
static a1m2_input_state_t g_input;
static pthread_mutex_t    g_input_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t     g_wake_cond = PTHREAD_COND_INITIALIZER;
static pthread_t          g_doom_tid;
static int                g_thread_started = 0;
static volatile int       g_stop = 0;
static uint32_t           g_last_ctrl_active = 0;

static uint64_t           g_start_ms = 0;
static uint32_t           g_frame_count = 0;
static uint64_t           g_fps_win_ms = 0;
static uint32_t           g_fps_win_frames = 0;
static uint32_t           g_fps_x10 = 350;

/* Safe exit() trapping for Doom worker thread (never terminate Sony's im.elf!) */
static sigjmp_buf         g_doom_jmp_buf;
static volatile int       g_doom_jmp_active = 0;
static volatile int       g_doom_exit_code = 0;

extern void __real_exit(int status) __attribute__((noreturn));
void __wrap_exit(int status)
{
    if (g_doom_jmp_active && g_thread_started && pthread_equal(pthread_self(), g_doom_tid)) {
        g_doom_exit_code = status;
        siglongjmp(g_doom_jmp_buf, status != 0 ? status : 1);
    }
    __real_exit(status);
}

int __wrap_system(const char *command)
{
    (void)command;
    return -1; /* Strictly forbid subshell spawning inside im.elf */
}

static uint64_t now_monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static void drain_ctrl_ring_locked(void)
{
    if (g_ctrl == NULL) {
        return;
    }
    uint32_t head = g_ctrl->ring_head;
    __sync_synchronize();
    uint32_t tail = g_ctrl->ring_tail;
    while (tail != head) {
        uint32_t ev = g_ctrl->ring[tail & A1M2_DOOM_EVT_RING_MASK];
        tail++;
        g_input.c3_held = g_ctrl->c3_held;
        g_input.active  = g_ctrl->active;
        (void)a1m2_input_process_event(&g_input, ev);
        g_ctrl->active = g_input.active;
    }
    g_ctrl->ring_tail = tail;
    g_last_ctrl_active = g_ctrl->active;
}

/* ============================================================================
 * 3. doomgeneric Platform Callbacks
 * ============================================================================ */

void DG_Init(void)
{
    g_start_ms = now_monotonic_ms();
    g_fps_win_ms = g_start_ms;
    g_fps_win_frames = 0;
    g_frame_count = 0;
}

void DG_DrawFrame(void)
{
    if (g_stop || (g_ctrl != NULL && g_ctrl->active == 0U)) {
        return;
    }

    g_frame_count++;
    g_fps_win_frames++;
    uint64_t now = now_monotonic_ms();
    uint64_t dt = now - g_fps_win_ms;
    if (dt >= 500ULL) {
        g_fps_x10 = (uint32_t)((g_fps_win_frames * 10000ULL) / dt);
        g_fps_win_frames = 0;
        g_fps_win_ms = now;
    }

    int weapon = 2;
    pthread_mutex_lock(&g_input_mtx);
    weapon = g_input.current_weapon;
    pthread_mutex_unlock(&g_input_mtx);

    disp_present_doom_frame((const uint32_t *)DG_ScreenBuffer, g_frame_count, g_fps_x10, weapon);
}

void DG_SleepMs(uint32_t ms)
{
    if (ms == 0) {
        return;
    }
    if (ms > 100) {
        ms = 100;
    }
    usleep(ms * 1000U);
}

uint32_t DG_GetTicksMs(void)
{
    uint64_t now = now_monotonic_ms();
    if (g_start_ms == 0) {
        g_start_ms = now;
    }
    return (uint32_t)(now - g_start_ms);
}

int DG_GetKey(int *pressed, unsigned char *doomKey)
{
    int ok = 0;
    pthread_mutex_lock(&g_input_mtx);
    drain_ctrl_ring_locked();
    ok = a1m2_input_pop_doom_key(&g_input, pressed, doomKey);
    pthread_mutex_unlock(&g_input_mtx);
    return ok;
}

void DG_SetWindowTitle(const char *title)
{
    (void)title;
}

/* ============================================================================
 * 4. Background DOOM Worker Thread
 * ============================================================================ */

static void *a1m2_doom_thread(void *arg)
{
    (void)arg;
    int doom_created = 0;
    int doom_faulted = 0;
    char wad_path[128];
    wad_path[0] = '\0';

    while (!g_stop) {
        if (g_ctrl == NULL || g_ctrl->active == 0U) {
            usleep(20000);
            continue;
        }

        if (doom_faulted) {
            disp_present_banner("DOOM A1 II: RUNTIME HALTED",
                                "DOOM EXITED SAFELY (CAMERA UNAFFECTED)",
                                "PRESS C3+C4 TO RETURN TO CAMERA");
            usleep(200000);
            continue;
        }

        if (!doom_created) {
            if (!a1m2_wad_locate(wad_path, sizeof(wad_path))) {
                disp_present_banner("DOOM A1 II: NO WAD FOUND",
                                    "PLACE FREEDOOM1.WAD AT A:/DOOM/FREEDOOM1.WAD",
                                    "PRESS C3+C4 TO RETURN TO CAMERA");
                usleep(200000);
                continue;
            }

            static char arg0[] = "doom_a1m2";
            static char arg1[] = "-iwad";
            static char arg3[] = "-nogui";
            static char arg4[] = "-config";
            static char arg5[] = "/tmp_wbshd/doom_default.cfg";
            static char arg6[] = "-extraconfig";
            static char arg7[] = "/tmp_wbshd/doom_extra.cfg";
            char *argv_buf[8] = { arg0, arg1, wad_path, arg3, arg4, arg5, arg6, arg7 };

            g_doom_jmp_active = 1;
            if (sigsetjmp(g_doom_jmp_buf, 1) == 0) {
                doomgeneric_Create(8, argv_buf);
                doom_created = 1;
            } else {
                g_doom_jmp_active = 0;
                doom_faulted = 1;
                continue;
            }
            g_doom_jmp_active = 0;
        }

        /* Run Doom ticks (~35 Hz) while active */
        while (!g_stop && g_ctrl != NULL && g_ctrl->active != 0U) {
            pthread_mutex_lock(&g_input_mtx);
            drain_ctrl_ring_locked();
            pthread_mutex_unlock(&g_input_mtx);

            g_doom_jmp_active = 1;
            if (sigsetjmp(g_doom_jmp_buf, 1) == 0) {
                doomgeneric_Tick();
            } else {
                g_doom_jmp_active = 0;
                doom_faulted = 1;
                break;
            }
            g_doom_jmp_active = 0;

            usleep(1000);
        }
    }

    return NULL;
}

/* ============================================================================
 * 5. Exported C ABI for libJit_a1m2_doom_install.so & Cave Stub
 * ============================================================================ */

A1M2_EXPORT int a1m2_doom_init(a1m2_doom_ctrl_t *ctrl)
{
    if (g_thread_started) {
        return 0;
    }

    g_ctrl = ctrl;
    g_stop = 0;
    g_last_ctrl_active = ctrl ? ctrl->active : 0U;

    pthread_mutex_lock(&g_input_mtx);
    a1m2_input_init(&g_input, ctrl ? (int)ctrl->active : 0);
    pthread_mutex_unlock(&g_input_mtx);

    disp_init(ctrl);

    int rc = pthread_create(&g_doom_tid, NULL, a1m2_doom_thread, NULL);
    if (rc != 0) {
        disp_shutdown();
        return -1;
    }
    g_thread_started = 1;
    return 0;
}

A1M2_EXPORT int a1m2_doom_on_input_event(uint32_t event_id)
{
    int swallowed = 0;

    pthread_mutex_lock(&g_input_mtx);
    if (g_ctrl != NULL) {
        /* If the AArch64 cave stub already flipped ctrl->active on C3+C4, synchronize cleanly */
        if (g_ctrl->active != g_last_ctrl_active) {
            g_input.c3_held = g_ctrl->c3_held;
            g_input.active  = g_ctrl->active;
            g_input.toggle_count = g_ctrl->toggle_count;
            g_last_ctrl_active = g_ctrl->active;
            g_ctrl->ring_tail = g_ctrl->ring_head;
            swallowed = 1;
        } else {
            g_input.c3_held = g_ctrl->c3_held;
            g_input.active  = g_ctrl->active;
            swallowed = a1m2_input_process_event(&g_input, event_id);
            g_ctrl->active = g_input.active;
            g_last_ctrl_active = g_ctrl->active;
            g_ctrl->ring_tail = g_ctrl->ring_head;
        }
    } else {
        swallowed = a1m2_input_process_event(&g_input, event_id);
    }
    pthread_cond_signal(&g_wake_cond);
    pthread_mutex_unlock(&g_input_mtx);

    return swallowed;
}

A1M2_EXPORT void a1m2_doom_shutdown(void)
{
    g_stop = 1;
    if (g_ctrl != NULL) {
        g_ctrl->active = 0U;
    }

    pthread_mutex_lock(&g_input_mtx);
    a1m2_input_set_active(&g_input, 0);
    pthread_cond_broadcast(&g_wake_cond);
    pthread_mutex_unlock(&g_input_mtx);

    if (g_thread_started) {
        pthread_join(g_doom_tid, NULL);
        g_thread_started = 0;
    }

    disp_shutdown();
    g_ctrl = NULL;
}
