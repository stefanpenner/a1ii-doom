/*
 * a1m2_doom_shared.h — Shared A1 II DOOM Input Mapper, Control Block & Framebuffer Scaler
 *
 * Compiled identically into:
 *   1. Native macOS 1024x682 SDL2 simulator (doomgeneric_mac_sim.c)
 *   2. AArch64 Sony A1 II camera runtime (doom_a1m2.so / doomgeneric_a1m2.c)
 *   3. Referenced for ABI layout by freestanding install/putback helpers & Unicorn tests
 */

#pragma once
#ifndef A1M2_DOOM_SHARED_H
#define A1M2_DOOM_SHARED_H

#include "a1m2_400_addrs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 1. Shared RAM Control Block ABI (Cave Stub <-> Loader <-> doom_a1m2.so)
 * ============================================================================
 * Allocated via anonymous mmap() in im.elf address space by libJit_a1m2_doom_install.so.
 * Offsets are pinned and verified by Unicorn tests (test_emu_doom_hook.py).
 */

#define A1M2_DOOM_CTRL_MAGIC            0x444F4F4DU  /* "DOOM" */
#define A1M2_DOOM_CTRL_VERSION          1U
#define A1M2_DOOM_EVT_RING_SIZE         64U          /* power of 2 */
#define A1M2_DOOM_EVT_RING_MASK         (A1M2_DOOM_EVT_RING_SIZE - 1U)

/* Fixed byte offsets used directly by the AArch64 cave stub */
#define A1M2_CTRL_OFF_MAGIC             0x00U
#define A1M2_CTRL_OFF_VERSION           0x04U
#define A1M2_CTRL_OFF_ACTIVE            0x08U
#define A1M2_CTRL_OFF_C3_HELD           0x0CU
#define A1M2_CTRL_OFF_RING_HEAD         0x10U
#define A1M2_CTRL_OFF_RING_TAIL         0x14U
#define A1M2_CTRL_OFF_TOGGLE_COUNT      0x18U
#define A1M2_CTRL_OFF_SWALLOWED_COUNT   0x1CU
#define A1M2_CTRL_OFF_ON_EVENT_FN       0x20U  /* int (*)(uint32_t event_id) */
#define A1M2_CTRL_OFF_SHUTDOWN_FN       0x28U  /* void (*)(void)             */
#define A1M2_CTRL_OFF_DOOM_DL_HANDLE    0x30U  /* void * from dlopen()       */
#define A1M2_CTRL_OFF_APPFW_BASE        0x38U  /* uintptr_t                  */
#define A1M2_CTRL_OFF_LIBOBJ_BASE       0x40U  /* uintptr_t                  */
#define A1M2_CTRL_OFF_RESERVED          0x48U  /* uint64_t                   */
#define A1M2_CTRL_OFF_RING              0x50U  /* uint32_t ring[64] (0x100B) */

typedef int  (*a1m2_doom_on_event_fn_t)(uint32_t event_id);
typedef void (*a1m2_doom_shutdown_fn_t)(void);

typedef struct a1m2_doom_ctrl {
    uint32_t                magic;            /* 0x00: A1M2_DOOM_CTRL_MAGIC */
    uint32_t                version;          /* 0x04: A1M2_DOOM_CTRL_VERSION */
    volatile uint32_t       active;           /* 0x08: 0 = pass-through, 1 = DOOM active */
    volatile uint32_t       c3_held;          /* 0x0C: 1 while C3 is held */
    volatile uint32_t       ring_head;        /* 0x10: producer index (cave stub) */
    volatile uint32_t       ring_tail;        /* 0x14: consumer index (doom thread) */
    volatile uint32_t       toggle_count;     /* 0x18: total C3+C4 toggles */
    volatile uint32_t       swallowed_count;  /* 0x1C: total events rewritten to NOOP */
    a1m2_doom_on_event_fn_t on_event_fn;      /* 0x20: optional callback in doom_a1m2.so */
    a1m2_doom_shutdown_fn_t shutdown_fn;      /* 0x28: optional cleanup callback */
    void                   *doom_dl_handle;   /* 0x30: dlopen() handle for doom_a1m2.so */
    uint64_t                appfw_base;       /* 0x38: appFw.so runtime base */
    uint64_t                libobj_base;      /* 0x40: libObj.so runtime base */
    uint64_t                reserved;         /* 0x48 */
    uint32_t                ring[A1M2_DOOM_EVT_RING_SIZE]; /* 0x50..0x150 */
} a1m2_doom_ctrl_t;

/* ============================================================================
 * 2. Shared Hardware Event -> DOOM Key Queue Mapper
 * ============================================================================ */

#define A1M2_KEY_QUEUE_SIZE             128U
#define A1M2_KEY_QUEUE_MASK             (A1M2_KEY_QUEUE_SIZE - 1U)

typedef struct a1m2_key_ev {
    uint8_t pressed;  /* 1 = key down, 0 = key up */
    uint8_t key;      /* doomkeys.h keycode */
} a1m2_key_ev_t;

typedef struct a1m2_input_state {
    volatile uint32_t active;
    volatile uint32_t c3_held;
    volatile uint32_t toggle_count;
    volatile uint32_t q_head;
    volatile uint32_t q_tail;
    int               current_weapon; /* 1..7 for dial cycling */
    a1m2_key_ev_t     queue[A1M2_KEY_QUEUE_SIZE];
} a1m2_input_state_t;

void a1m2_input_init(a1m2_input_state_t *st, int start_active);
void a1m2_input_set_active(a1m2_input_state_t *st, int active);
int  a1m2_input_is_active(const a1m2_input_state_t *st);
void a1m2_input_push_doom_key(a1m2_input_state_t *st, int pressed, unsigned char doom_key);
int  a1m2_input_pop_doom_key(a1m2_input_state_t *st, int *pressed, unsigned char *doom_key);

/*
 * Process one raw Sony A1 II hardware event ID (from process_input_event x1+8).
 * Returns:
 *   1 if the event MUST be swallowed (rewritten to A1M2_EVT_NOOP_ON)
 *   0 if the event passes through untouched to Sony's camera UI
 *
 * Toggle combo: hold C3 (0x02150006) + press C4/Delete (0x02030000).
 */
int a1m2_input_process_event(a1m2_input_state_t *st, uint32_t event_id);

/* ============================================================================
 * 3. Shared Integer Scalers & Sony A1 II Rear-LCD Status Bezel
 * ============================================================================ */

#define A1M2_DOOM_SRC_W                 320U
#define A1M2_DOOM_SRC_H                 200U

/* 1024x682 rear LCD geometry: 3x integer scale (960x600) centered at (32, 41) */
#define A1M2_SIM_SCALE                  3U
#define A1M2_SIM_VIEW_W                 (A1M2_DOOM_SRC_W * A1M2_SIM_SCALE)  /* 960 */
#define A1M2_SIM_VIEW_H                 (A1M2_DOOM_SRC_H * A1M2_SIM_SCALE)  /* 600 */
#define A1M2_SIM_OFF_X                  ((A1M2_LCD_PHYS_WIDTH - A1M2_SIM_VIEW_W) / 2U)   /* 32 */
#define A1M2_SIM_OFF_Y                  ((A1M2_LCD_PHYS_HEIGHT - A1M2_SIM_VIEW_H) / 2U)  /* 41 */

/* 640x480 GRM OSD plane geometry: 2x integer scale (640x400) centered at (0, 40) */
#define A1M2_OSD_SCALE                  2U
#define A1M2_OSD_VIEW_W                 (A1M2_DOOM_SRC_W * A1M2_OSD_SCALE)  /* 640 */
#define A1M2_OSD_VIEW_H                 (A1M2_DOOM_SRC_H * A1M2_OSD_SCALE)  /* 400 */
#define A1M2_OSD_OFF_X                  ((A1M2_OSD_WIDTH - A1M2_OSD_VIEW_W) / 2U)        /* 0  */
#define A1M2_OSD_OFF_Y                  ((A1M2_OSD_HEIGHT - A1M2_OSD_VIEW_H) / 2U)       /* 40 */

/* Blit 320x200 0x00RRGGBB DG_ScreenBuffer into 1024x682 0xFFRRGGBB XRGB8888 buffer */
void a1m2_blit_1024x682_xrgb8888(uint32_t *dst,
                                 const uint32_t *doom320x200,
                                 uint32_t frame_count,
                                 uint32_t fps_x10,
                                 int active_weapon);

/* Blit 320x200 0x00RRGGBB DG_ScreenBuffer into 640x480 GRM Format 2 (LE u32 0xRRGGBBAA, alpha=0xFF) */
void a1m2_blit_640x480_grm_fmt2(uint32_t *dst,
                                uint32_t row_pixels,
                                const uint32_t *doom320x200,
                                uint32_t frame_count,
                                uint32_t fps_x10,
                                int active_weapon);

/* Blit 320x200 0x00RRGGBB DG_ScreenBuffer into 640x480 GRM Format 1 (LE u16 RGBA4444, alpha=0xF) */
void a1m2_blit_640x480_grm_fmt1(uint16_t *dst,
                                uint32_t row_pixels,
                                const uint32_t *doom320x200,
                                uint32_t frame_count,
                                uint32_t fps_x10,
                                int active_weapon);

/* Draw simulated Sony A1 II 1024x682 Live View HUD when Doom is toggled off in macOS simulator */
void a1m2_draw_liveview_1024x682_xrgb8888(uint32_t *dst, uint32_t tick_ms);

/* Draw a clean status/error banner onto the 640x480 GRM OSD (e.g. if no WAD is present) */
void a1m2_draw_banner_640x480_grm_fmt2(uint32_t *dst, uint32_t row_pixels,
                                       const char *title, const char *line1, const char *line2);
void a1m2_draw_banner_640x480_grm_fmt1(uint16_t *dst, uint32_t row_pixels,
                                       const char *title, const char *line1, const char *line2);

#ifdef __cplusplus
}
#endif

#endif /* A1M2_DOOM_SHARED_H */
