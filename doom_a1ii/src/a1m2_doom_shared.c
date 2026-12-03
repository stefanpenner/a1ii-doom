/*
 * a1m2_doom_shared.c — Shared A1 II DOOM Input Mapper, Integer Scaler & Telemetry Bezel
 */

#include "a1m2_doom_shared.h"
#include "doomkeys.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ============================================================================
 * 1. Hardware Input Event -> DOOM Key Queue Mapper
 * ============================================================================ */

void a1m2_input_init(a1m2_input_state_t *st, int start_active)
{
    memset(st, 0, sizeof(*st));
    st->active = start_active ? 1U : 0U;
    st->current_weapon = 2; /* pistol default */
}

void a1m2_input_set_active(a1m2_input_state_t *st, int active)
{
    st->active = active ? 1U : 0U;
}

int a1m2_input_is_active(const a1m2_input_state_t *st)
{
    return st->active != 0U;
}

void a1m2_input_push_doom_key(a1m2_input_state_t *st, int pressed, unsigned char doom_key)
{
    uint32_t head = st->q_head;
    uint32_t next = (head + 1U) & A1M2_KEY_QUEUE_MASK;
    if (next == st->q_tail) {
        return; /* queue full, drop newest safely */
    }
    st->queue[head].pressed = pressed ? 1U : 0U;
    st->queue[head].key = doom_key;
    __sync_synchronize();
    st->q_head = next;
}

int a1m2_input_pop_doom_key(a1m2_input_state_t *st, int *pressed, unsigned char *doom_key)
{
    uint32_t tail = st->q_tail;
    if (tail == st->q_head) {
        return 0;
    }
    *pressed = (int)st->queue[tail].pressed;
    *doom_key = st->queue[tail].key;
    __sync_synchronize();
    st->q_tail = (tail + 1U) & A1M2_KEY_QUEUE_MASK;
    return 1;
}

static void push_tap(a1m2_input_state_t *st, unsigned char doom_key)
{
    a1m2_input_push_doom_key(st, 1, doom_key);
    a1m2_input_push_doom_key(st, 0, doom_key);
}

static void release_all_movement_keys(a1m2_input_state_t *st)
{
    static const unsigned char keys[] = {
        KEY_UPARROW, KEY_DOWNARROW, KEY_LEFTARROW, KEY_RIGHTARROW,
        KEY_STRAFE_L, KEY_STRAFE_R, KEY_FIRE, KEY_USE, KEY_RSHIFT
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        a1m2_input_push_doom_key(st, 0, keys[i]);
    }
}

int a1m2_input_process_event(a1m2_input_state_t *st, uint32_t event_id)
{
    /* Track C3 hold state regardless of active mode so C3+C4 chord always works */
    if (event_id == A1M2_EVT_C3_ON) {
        st->c3_held = 1U;
        if (!st->active) {
            return 0; /* pass through single C3 when Doom is inactive */
        }
        /* When Doom is active, C3 press also opens/closes Automap (TAB) */
        a1m2_input_push_doom_key(st, 1, KEY_TAB);
        return 1;
    }
    if (event_id == A1M2_EVT_C3_OFF) {
        st->c3_held = 0U;
        if (!st->active) {
            return 0;
        }
        a1m2_input_push_doom_key(st, 0, KEY_TAB);
        return 1;
    }

    /* Toggle chord: C3 held + C4/Delete pressed */
    if (event_id == A1M2_EVT_DELETE_ON && st->c3_held) {
        st->active ^= 1U;
        st->toggle_count++;
        release_all_movement_keys(st);
        return 1; /* swallow toggle press */
    }

    if (!st->active) {
        return 0; /* Doom inactive -> pass all camera events through untouched */
    }

    /* Doom is ACTIVE: translate hardware buttons to Doom keys and swallow ALL events */
    switch (event_id) {
        /* Control Wheel D-pad */
        case A1M2_EVT_UP_ON:        a1m2_input_push_doom_key(st, 1, KEY_UPARROW); break;
        case A1M2_EVT_UP_OFF:       a1m2_input_push_doom_key(st, 0, KEY_UPARROW); break;
        case A1M2_EVT_DOWN_ON:      a1m2_input_push_doom_key(st, 1, KEY_DOWNARROW); break;
        case A1M2_EVT_DOWN_OFF:     a1m2_input_push_doom_key(st, 0, KEY_DOWNARROW); break;
        case A1M2_EVT_LEFT_ON:      a1m2_input_push_doom_key(st, 1, KEY_LEFTARROW); break;
        case A1M2_EVT_LEFT_OFF:     a1m2_input_push_doom_key(st, 0, KEY_LEFTARROW); break;
        case A1M2_EVT_RIGHT_ON:     a1m2_input_push_doom_key(st, 1, KEY_RIGHTARROW); break;
        case A1M2_EVT_RIGHT_OFF:    a1m2_input_push_doom_key(st, 0, KEY_RIGHTARROW); break;

        /* Control Wheel Center: Enter + Fire */
        case A1M2_EVT_CENTER_ON:
            a1m2_input_push_doom_key(st, 1, KEY_ENTER);
            a1m2_input_push_doom_key(st, 1, KEY_FIRE);
            break;
        case A1M2_EVT_CENTER_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_ENTER);
            a1m2_input_push_doom_key(st, 0, KEY_FIRE);
            break;

        /* Multi-Selector 8-Way Joystick */
        case A1M2_EVT_JOY_UP_ON:    a1m2_input_push_doom_key(st, 1, KEY_UPARROW); break;
        case A1M2_EVT_JOY_UP_OFF:   a1m2_input_push_doom_key(st, 0, KEY_UPARROW); break;
        case A1M2_EVT_JOY_DOWN_ON:  a1m2_input_push_doom_key(st, 1, KEY_DOWNARROW); break;
        case A1M2_EVT_JOY_DOWN_OFF: a1m2_input_push_doom_key(st, 0, KEY_DOWNARROW); break;
        case A1M2_EVT_JOY_LEFT_ON:  a1m2_input_push_doom_key(st, 1, KEY_LEFTARROW); break;
        case A1M2_EVT_JOY_LEFT_OFF: a1m2_input_push_doom_key(st, 0, KEY_LEFTARROW); break;
        case A1M2_EVT_JOY_RIGHT_ON: a1m2_input_push_doom_key(st, 1, KEY_RIGHTARROW); break;
        case A1M2_EVT_JOY_RIGHT_OFF:a1m2_input_push_doom_key(st, 0, KEY_RIGHTARROW); break;
        case A1M2_EVT_JOY_RIGHT_UP_ON:
            a1m2_input_push_doom_key(st, 1, KEY_UPARROW);
            a1m2_input_push_doom_key(st, 1, KEY_RIGHTARROW);
            break;
        case A1M2_EVT_JOY_RIGHT_UP_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_UPARROW);
            a1m2_input_push_doom_key(st, 0, KEY_RIGHTARROW);
            break;
        case A1M2_EVT_JOY_RIGHT_DOWN_ON:
            a1m2_input_push_doom_key(st, 1, KEY_DOWNARROW);
            a1m2_input_push_doom_key(st, 1, KEY_RIGHTARROW);
            break;
        case A1M2_EVT_JOY_RIGHT_DOWN_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_DOWNARROW);
            a1m2_input_push_doom_key(st, 0, KEY_RIGHTARROW);
            break;
        case A1M2_EVT_JOY_LEFT_UP_ON:
            a1m2_input_push_doom_key(st, 1, KEY_UPARROW);
            a1m2_input_push_doom_key(st, 1, KEY_LEFTARROW);
            break;
        case A1M2_EVT_JOY_LEFT_UP_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_UPARROW);
            a1m2_input_push_doom_key(st, 0, KEY_LEFTARROW);
            break;
        case A1M2_EVT_JOY_LEFT_DOWN_ON:
            a1m2_input_push_doom_key(st, 1, KEY_DOWNARROW);
            a1m2_input_push_doom_key(st, 1, KEY_LEFTARROW);
            break;
        case A1M2_EVT_JOY_LEFT_DOWN_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_DOWNARROW);
            a1m2_input_push_doom_key(st, 0, KEY_LEFTARROW);
            break;
        case A1M2_EVT_JOY_ENTER_ON:
            a1m2_input_push_doom_key(st, 1, KEY_USE);
            a1m2_input_push_doom_key(st, 1, KEY_ENTER);
            break;
        case A1M2_EVT_JOY_ENTER_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_USE);
            a1m2_input_push_doom_key(st, 0, KEY_ENTER);
            break;

        /* Primary combat / interaction buttons */
        case A1M2_EVT_AFON_ON:
        case A1M2_EVT_C1_ON:
            a1m2_input_push_doom_key(st, 1, KEY_FIRE);
            break;
        case A1M2_EVT_AFON_OFF:
        case A1M2_EVT_C1_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_FIRE);
            break;

        case A1M2_EVT_AEL_ON:
        case A1M2_EVT_C2_ON:
            a1m2_input_push_doom_key(st, 1, KEY_USE);
            break;
        case A1M2_EVT_AEL_OFF:
        case A1M2_EVT_C2_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_USE);
            break;

        /* Strafe Left (Fn) / Strafe Right (Playback) */
        case A1M2_EVT_FN_ON:        a1m2_input_push_doom_key(st, 1, KEY_STRAFE_L); break;
        case A1M2_EVT_FN_OFF:       a1m2_input_push_doom_key(st, 0, KEY_STRAFE_L); break;
        case A1M2_EVT_PLAY_ON:      a1m2_input_push_doom_key(st, 1, KEY_STRAFE_R); break;
        case A1M2_EVT_PLAY_OFF:     a1m2_input_push_doom_key(st, 0, KEY_STRAFE_R); break;

        /* Run (C5 front button or Movie REC) */
        case A1M2_EVT_C5_ON:
        case A1M2_EVT_MOVIE_REC_ON:
            a1m2_input_push_doom_key(st, 1, KEY_RSHIFT);
            break;
        case A1M2_EVT_C5_OFF:
        case A1M2_EVT_MOVIE_REC_OFF:
            a1m2_input_push_doom_key(st, 0, KEY_RSHIFT);
            break;

        /* Menu -> Escape */
        case A1M2_EVT_MENU_ON:      a1m2_input_push_doom_key(st, 1, KEY_ESCAPE); break;
        case A1M2_EVT_MENU_OFF:     a1m2_input_push_doom_key(st, 0, KEY_ESCAPE); break;

        /* C4/Delete without C3 held -> 'y' (confirm quit/prompt in Doom) */
        case A1M2_EVT_DELETE_ON:    a1m2_input_push_doom_key(st, 1, 'y'); break;
        case A1M2_EVT_DELETE_OFF:   a1m2_input_push_doom_key(st, 0, 'y'); break;

        /* Front / Rear dials -> cycle weapons 1..7 */
        case A1M2_EVT_WHEEL2_RIGHT:
        case A1M2_EVT_WHEEL3_RIGHT:
            st->current_weapon++;
            if (st->current_weapon > 7) st->current_weapon = 1;
            push_tap(st, (unsigned char)('0' + st->current_weapon));
            break;
        case A1M2_EVT_WHEEL2_LEFT:
        case A1M2_EVT_WHEEL3_LEFT:
            st->current_weapon--;
            if (st->current_weapon < 1) st->current_weapon = 7;
            push_tap(st, (unsigned char)('0' + st->current_weapon));
            break;

        /* Rear wheel -> turn impulses */
        case A1M2_EVT_WHEEL_RIGHT:  push_tap(st, KEY_RIGHTARROW); break;
        case A1M2_EVT_WHEEL_LEFT:   push_tap(st, KEY_LEFTARROW); break;

        default:
            /* Still swallow every unknown/repeat/dial event so camera UI never reacts */
            break;
    }

    return 1;
}

/* ============================================================================
 * 2. Compact Built-In 5x7 Pixel Font (ASCII 32..95) for Crisp Sony A1 II Bezel
 * ============================================================================ */

static const uint8_t FONT_5X7[64][7] = {
    /* 32 ' ' */ {0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    /* 33 '!' */ {0x04,0x04,0x04,0x04,0x04,0x00,0x04},
    /* 34 '"' */ {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00},
    /* 35 '#' */ {0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00},
    /* 36 '$' */ {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04},
    /* 37 '%' */ {0x18,0x19,0x02,0x04,0x08,0x13,0x03},
    /* 38 '&' */ {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D},
    /* 39 ''' */ {0x04,0x04,0x00,0x00,0x00,0x00,0x00},
    /* 40 '(' */ {0x02,0x04,0x08,0x08,0x08,0x04,0x02},
    /* 41 ')' */ {0x08,0x04,0x02,0x02,0x02,0x04,0x08},
    /* 42 '*' */ {0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00},
    /* 43 '+' */ {0x00,0x04,0x04,0x1F,0x04,0x04,0x00},
    /* 44 ',' */ {0x00,0x00,0x00,0x00,0x00,0x04,0x08},
    /* 45 '-' */ {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
    /* 46 '.' */ {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C},
    /* 47 '/' */ {0x01,0x01,0x02,0x04,0x08,0x10,0x10},
    /* 48 '0' */ {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},
    /* 49 '1' */ {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    /* 50 '2' */ {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F},
    /* 51 '3' */ {0x1F,0x02,0x04,0x06,0x01,0x11,0x0E},
    /* 52 '4' */ {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},
    /* 53 '5' */ {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    /* 54 '6' */ {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},
    /* 55 '7' */ {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    /* 56 '8' */ {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
    /* 57 '9' */ {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    /* 58 ':' */ {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00},
    /* 59 ';' */ {0x00,0x04,0x04,0x00,0x04,0x04,0x08},
    /* 60 '<' */ {0x02,0x04,0x08,0x10,0x08,0x04,0x02},
    /* 61 '=' */ {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},
    /* 62 '>' */ {0x08,0x04,0x02,0x01,0x02,0x04,0x08},
    /* 63 '?' */ {0x0E,0x11,0x01,0x02,0x04,0x00,0x04},
    /* 64 '@' */ {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E},
    /* 65 'A' */ {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},
    /* 66 'B' */ {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
    /* 67 'C' */ {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
    /* 68 'D' */ {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
    /* 69 'E' */ {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
    /* 70 'F' */ {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    /* 71 'G' */ {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},
    /* 72 'H' */ {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
    /* 73 'I' */ {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
    /* 74 'J' */ {0x07,0x02,0x02,0x02,0x12,0x12,0x0C},
    /* 75 'K' */ {0x11,0x12,0x14,0x18,0x14,0x12,0x11},
    /* 76 'L' */ {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
    /* 77 'M' */ {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
    /* 78 'N' */ {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
    /* 79 'O' */ {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
    /* 80 'P' */ {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
    /* 81 'Q' */ {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},
    /* 82 'R' */ {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
    /* 83 'S' */ {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},
    /* 84 'T' */ {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
    /* 85 'U' */ {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
    /* 86 'V' */ {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
    /* 87 'W' */ {0x11,0x11,0x11,0x15,0x15,0x1B,0x11},
    /* 88 'X' */ {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
    /* 89 'Y' */ {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},
    /* 90 'Z' */ {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
    /* 91 '[' */ {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E},
    /* 92 '\' */ {0x10,0x10,0x08,0x04,0x02,0x01,0x01},
    /* 93 ']' */ {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E},
    /* 94 '^' */ {0x04,0x0A,0x11,0x00,0x00,0x00,0x00},
    /* 95 '_' */ {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}
};

static char to_upper_ascii(char c)
{
    if (c >= 'a' && c <= 'z') return (char)(c - ('a' - 'A'));
    if (c < 32 || c > 95) return ' ';
    return c;
}

static void fmt_u32(char *buf, uint32_t v)
{
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v > 0U && n < 15);
    int k = 0;
    while (n > 0) buf[k++] = tmp[--n];
    buf[k] = '\0';
}

static void append_str(char *dst, size_t cap, const char *s)
{
    size_t n = strlen(dst);
    while (*s && n + 1 < cap) dst[n++] = *s++;
    dst[n] = '\0';
}

/* ---- XRGB8888 (0xFFRRGGBB) helpers for 1024x682 ---- */

static void draw_rect_xrgb(uint32_t *dst, uint32_t w, uint32_t h,
                           uint32_t x, uint32_t y, uint32_t rw, uint32_t rh, uint32_t col)
{
    for (uint32_t j = 0; j < rh && (y + j) < h; j++) {
        uint32_t *row = dst + (size_t)(y + j) * w + x;
        for (uint32_t i = 0; i < rw && (x + i) < w; i++) {
            row[i] = col;
        }
    }
}

static void draw_text_xrgb(uint32_t *dst, uint32_t w, uint32_t h,
                           uint32_t x, uint32_t y, const char *s, uint32_t col, uint32_t scale)
{
    uint32_t cx = x;
    for (; *s; s++) {
        char ch = to_upper_ascii(*s);
        const uint8_t *g = FONT_5X7[ch - 32];
        for (uint32_t r = 0; r < 7; r++) {
            uint8_t bits = g[r];
            for (uint32_t c = 0; c < 5; c++) {
                if (bits & (1U << (4U - c))) {
                    draw_rect_xrgb(dst, w, h, cx + c * scale, y + r * scale, scale, scale, col);
                }
            }
        }
        cx += 6U * scale;
    }
}

/* ---- GRM Format 2 (LE u32 0xRRGGBBAA, alpha=0xFF) helpers for 640x480 ---- */

static void draw_rect_fmt2(uint32_t *dst, uint32_t stride, uint32_t w, uint32_t h,
                           uint32_t x, uint32_t y, uint32_t rw, uint32_t rh, uint32_t col)
{
    for (uint32_t j = 0; j < rh && (y + j) < h; j++) {
        uint32_t *row = dst + (size_t)(y + j) * stride + x;
        for (uint32_t i = 0; i < rw && (x + i) < w; i++) {
            row[i] = col;
        }
    }
}

static void draw_text_fmt2(uint32_t *dst, uint32_t stride, uint32_t w, uint32_t h,
                           uint32_t x, uint32_t y, const char *s, uint32_t col, uint32_t scale)
{
    uint32_t cx = x;
    for (; *s; s++) {
        char ch = to_upper_ascii(*s);
        const uint8_t *g = FONT_5X7[ch - 32];
        for (uint32_t r = 0; r < 7; r++) {
            uint8_t bits = g[r];
            for (uint32_t c = 0; c < 5; c++) {
                if (bits & (1U << (4U - c))) {
                    draw_rect_fmt2(dst, stride, w, h, cx + c * scale, y + r * scale, scale, scale, col);
                }
            }
        }
        cx += 6U * scale;
    }
}

/* ---- GRM Format 1 (LE u16 0xRGBA, alpha=0xF) helpers for 640x480 ---- */

static void draw_rect_fmt1(uint16_t *dst, uint32_t stride, uint32_t w, uint32_t h,
                           uint32_t x, uint32_t y, uint32_t rw, uint32_t rh, uint16_t col)
{
    for (uint32_t j = 0; j < rh && (y + j) < h; j++) {
        uint16_t *row = dst + (size_t)(y + j) * stride + x;
        for (uint32_t i = 0; i < rw && (x + i) < w; i++) {
            row[i] = col;
        }
    }
}

static void draw_text_fmt1(uint16_t *dst, uint32_t stride, uint32_t w, uint32_t h,
                           uint32_t x, uint32_t y, const char *s, uint16_t col, uint32_t scale)
{
    uint32_t cx = x;
    for (; *s; s++) {
        char ch = to_upper_ascii(*s);
        const uint8_t *g = FONT_5X7[ch - 32];
        for (uint32_t r = 0; r < 7; r++) {
            uint8_t bits = g[r];
            for (uint32_t c = 0; c < 5; c++) {
                if (bits & (1U << (4U - c))) {
                    draw_rect_fmt1(dst, stride, w, h, cx + c * scale, y + r * scale, scale, scale, col);
                }
            }
        }
        cx += 6U * scale;
    }
}

/* ============================================================================
 * 3. Public Blit & HUD Functions
 * ============================================================================ */

void a1m2_blit_1024x682_xrgb8888(uint32_t *dst,
                                 const uint32_t *doom320x200,
                                 uint32_t frame_count,
                                 uint32_t fps_x10,
                                 int active_weapon)
{
    const uint32_t W = A1M2_LCD_PHYS_WIDTH;   /* 1024 */
    const uint32_t H = A1M2_LCD_PHYS_HEIGHT;  /* 682 */
    const uint32_t col_bg     = 0xFF0E1014U;
    const uint32_t col_bar    = 0xFF141820U;
    const uint32_t col_border = 0xFFD96420U;  /* Sony Alpha orange accent */
    const uint32_t col_text   = 0xFFE6EAF0U;
    const uint32_t col_dim    = 0xFF8C96A8U;
    const uint32_t col_orange = 0xFFFF7A26U;

    /* Top & bottom bezel bars + side pillars */
    draw_rect_xrgb(dst, W, H, 0, 0, W, A1M2_SIM_OFF_Y, col_bar);
    draw_rect_xrgb(dst, W, H, 0, A1M2_SIM_OFF_Y + A1M2_SIM_VIEW_H, W, H - (A1M2_SIM_OFF_Y + A1M2_SIM_VIEW_H), col_bar);
    draw_rect_xrgb(dst, W, H, 0, A1M2_SIM_OFF_Y, A1M2_SIM_OFF_X, A1M2_SIM_VIEW_H, col_bg);
    draw_rect_xrgb(dst, W, H, A1M2_SIM_OFF_X + A1M2_SIM_VIEW_W, A1M2_SIM_OFF_Y,
                   W - (A1M2_SIM_OFF_X + A1M2_SIM_VIEW_W), A1M2_SIM_VIEW_H, col_bg);

    /* Subtle 1px Sony Alpha frame accent around 960x600 game viewport */
    draw_rect_xrgb(dst, W, H, A1M2_SIM_OFF_X - 2, A1M2_SIM_OFF_Y - 2, A1M2_SIM_VIEW_W + 4, 2, col_border);
    draw_rect_xrgb(dst, W, H, A1M2_SIM_OFF_X - 2, A1M2_SIM_OFF_Y + A1M2_SIM_VIEW_H, A1M2_SIM_VIEW_W + 4, 2, col_border);
    draw_rect_xrgb(dst, W, H, A1M2_SIM_OFF_X - 2, A1M2_SIM_OFF_Y, 2, A1M2_SIM_VIEW_H, col_border);
    draw_rect_xrgb(dst, W, H, A1M2_SIM_OFF_X + A1M2_SIM_VIEW_W, A1M2_SIM_OFF_Y, 2, A1M2_SIM_VIEW_H, col_border);

    /* Integer 3x nearest-neighbor scale: 320x200 -> 960x600 */
    for (uint32_t sy = 0; sy < A1M2_DOOM_SRC_H; sy++) {
        const uint32_t *src = doom320x200 + (size_t)sy * A1M2_DOOM_SRC_W;
        uint32_t dy = A1M2_SIM_OFF_Y + sy * 3U;
        uint32_t *r0 = dst + (size_t)dy * W + A1M2_SIM_OFF_X;
        uint32_t *r1 = r0 + W;
        uint32_t *r2 = r1 + W;
        for (uint32_t sx = 0; sx < A1M2_DOOM_SRC_W; sx++) {
            uint32_t px = src[sx] | 0xFF000000U;
            uint32_t ox = sx * 3U;
            r0[ox] = px; r0[ox + 1] = px; r0[ox + 2] = px;
            r1[ox] = px; r1[ox + 1] = px; r1[ox + 2] = px;
            r2[ox] = px; r2[ox + 1] = px; r2[ox + 2] = px;
        }
    }

    /* Top bezel telemetry */
    draw_text_xrgb(dst, W, H, 16, 12, "SONY ILCE-1M2", col_orange, 2);
    draw_text_xrgb(dst, W, H, 194, 12, "FW 4.00  RAM-ONLY", col_text, 2);
    draw_text_xrgb(dst, W, H, 458, 12, "DOOM 3X (960X600)", col_text, 2);

    char stat_buf[48] = "FPS ";
    char num_buf[16];
    fmt_u32(num_buf, fps_x10 / 10U);
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    append_str(stat_buf, sizeof(stat_buf), ".");
    fmt_u32(num_buf, fps_x10 % 10U);
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    append_str(stat_buf, sizeof(stat_buf), "  WPN ");
    fmt_u32(num_buf, (uint32_t)(active_weapon > 0 ? active_weapon : 1));
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    draw_text_xrgb(dst, W, H, 760, 12, stat_buf, col_orange, 2);

    /* Bottom bezel control legend + frame counter */
    draw_text_xrgb(dst, W, H, 16, 654,
                   "D-PAD:MOVE  AF-ON:FIRE  AEL:USE  FN/PLAY:STRAFE  DIAL:WPN  MENU:ESC  C3+C4:EXIT",
                   col_dim, 1);

    char frm_buf[32] = "FRM ";
    fmt_u32(num_buf, frame_count);
    append_str(frm_buf, sizeof(frm_buf), num_buf);
    draw_text_xrgb(dst, W, H, 916, 654, frm_buf, col_text, 1);
}

void a1m2_blit_640x480_grm_fmt2(uint32_t *dst,
                                uint32_t row_pixels,
                                const uint32_t *doom320x200,
                                uint32_t frame_count,
                                uint32_t fps_x10,
                                int active_weapon)
{
    const uint32_t W = A1M2_OSD_WIDTH;   /* 640 */
    const uint32_t H = A1M2_OSD_HEIGHT;  /* 480 */
    const uint32_t col_bar    = a1m2_pack_fmt2_abgr8888(18, 22, 30, 255);
    const uint32_t col_border = a1m2_pack_fmt2_abgr8888(224, 104, 34, 255);
    const uint32_t col_text   = a1m2_pack_fmt2_abgr8888(232, 236, 242, 255);
    const uint32_t col_orange = a1m2_pack_fmt2_abgr8888(255, 128, 40, 255);
    const uint32_t col_dim    = a1m2_pack_fmt2_abgr8888(152, 162, 180, 255);

    /* Top & bottom 40px OSD bezels */
    draw_rect_fmt2(dst, row_pixels, W, H, 0, 0, W, A1M2_OSD_OFF_Y, col_bar);
    draw_rect_fmt2(dst, row_pixels, W, H, 0, A1M2_OSD_OFF_Y + A1M2_OSD_VIEW_H,
                   W, H - (A1M2_OSD_OFF_Y + A1M2_OSD_VIEW_H), col_bar);
    draw_rect_fmt2(dst, row_pixels, W, H, 0, A1M2_OSD_OFF_Y - 2, W, 2, col_border);
    draw_rect_fmt2(dst, row_pixels, W, H, 0, A1M2_OSD_OFF_Y + A1M2_OSD_VIEW_H, W, 2, col_border);

    /* Integer 2x nearest-neighbor scale: 320x200 -> 640x400, packing 0x00RRGGBB -> LE 0xRRGGBBFF */
    for (uint32_t sy = 0; sy < A1M2_DOOM_SRC_H; sy++) {
        const uint32_t *src = doom320x200 + (size_t)sy * A1M2_DOOM_SRC_W;
        uint32_t dy = A1M2_OSD_OFF_Y + sy * 2U;
        uint32_t *r0 = dst + (size_t)dy * row_pixels;
        uint32_t *r1 = r0 + row_pixels;
        for (uint32_t sx = 0; sx < A1M2_DOOM_SRC_W; sx++) {
            uint32_t rgb = src[sx];
            uint32_t px = ((rgb & 0x00FFFFFFU) << 8) | 0x000000FFU;
            uint32_t ox = sx * 2U;
            r0[ox] = px; r0[ox + 1] = px;
            r1[ox] = px; r1[ox + 1] = px;
        }
    }

    draw_text_fmt2(dst, row_pixels, W, H, 10, 12, "ILCE-1M2 4.00", col_orange, 2);
    draw_text_fmt2(dst, row_pixels, W, H, 190, 12, "DOOM OSD 2X", col_text, 2);

    char stat_buf[40] = "FPS ";
    char num_buf[16];
    fmt_u32(num_buf, fps_x10 / 10U);
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    append_str(stat_buf, sizeof(stat_buf), " W");
    fmt_u32(num_buf, (uint32_t)(active_weapon > 0 ? active_weapon : 1));
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    append_str(stat_buf, sizeof(stat_buf), " #");
    fmt_u32(num_buf, frame_count);
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    draw_text_fmt2(dst, row_pixels, W, H, 388, 16, stat_buf, col_orange, 1);

    draw_text_fmt2(dst, row_pixels, W, H, 10, 456,
                   "DPAD:MOVE AFON:FIRE AEL:USE FN/PLAY:STRF DIAL:WPN MENU:ESC C3+C4:EXIT",
                   col_dim, 1);
}

void a1m2_blit_640x480_grm_fmt1(uint16_t *dst,
                                uint32_t row_pixels,
                                const uint32_t *doom320x200,
                                uint32_t frame_count,
                                uint32_t fps_x10,
                                int active_weapon)
{
    const uint32_t W = A1M2_OSD_WIDTH;
    const uint32_t H = A1M2_OSD_HEIGHT;
    const uint16_t col_bar    = a1m2_pack_fmt1_rgba4444(18, 22, 30, 255);
    const uint16_t col_border = a1m2_pack_fmt1_rgba4444(224, 104, 34, 255);
    const uint16_t col_text   = a1m2_pack_fmt1_rgba4444(232, 236, 242, 255);
    const uint16_t col_orange = a1m2_pack_fmt1_rgba4444(255, 128, 40, 255);
    const uint16_t col_dim    = a1m2_pack_fmt1_rgba4444(152, 162, 180, 255);

    draw_rect_fmt1(dst, row_pixels, W, H, 0, 0, W, A1M2_OSD_OFF_Y, col_bar);
    draw_rect_fmt1(dst, row_pixels, W, H, 0, A1M2_OSD_OFF_Y + A1M2_OSD_VIEW_H,
                   W, H - (A1M2_OSD_OFF_Y + A1M2_OSD_VIEW_H), col_bar);
    draw_rect_fmt1(dst, row_pixels, W, H, 0, A1M2_OSD_OFF_Y - 2, W, 2, col_border);
    draw_rect_fmt1(dst, row_pixels, W, H, 0, A1M2_OSD_OFF_Y + A1M2_OSD_VIEW_H, W, 2, col_border);

    for (uint32_t sy = 0; sy < A1M2_DOOM_SRC_H; sy++) {
        const uint32_t *src = doom320x200 + (size_t)sy * A1M2_DOOM_SRC_W;
        uint32_t dy = A1M2_OSD_OFF_Y + sy * 2U;
        uint16_t *r0 = dst + (size_t)dy * row_pixels;
        uint16_t *r1 = r0 + row_pixels;
        for (uint32_t sx = 0; sx < A1M2_DOOM_SRC_W; sx++) {
            uint32_t rgb = src[sx];
            uint16_t px = (uint16_t)(((rgb >> 8) & 0xF000U) |
                                     ((rgb >> 4) & 0x0F00U) |
                                     ((rgb >> 0) & 0x00F0U) |
                                     0x000FU);
            uint32_t ox = sx * 2U;
            r0[ox] = px; r0[ox + 1] = px;
            r1[ox] = px; r1[ox + 1] = px;
        }
    }

    draw_text_fmt1(dst, row_pixels, W, H, 10, 12, "ILCE-1M2 4.00", col_orange, 2);
    draw_text_fmt1(dst, row_pixels, W, H, 190, 12, "DOOM OSD 2X", col_text, 2);

    char stat_buf[40] = "FPS ";
    char num_buf[16];
    fmt_u32(num_buf, fps_x10 / 10U);
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    append_str(stat_buf, sizeof(stat_buf), " W");
    fmt_u32(num_buf, (uint32_t)(active_weapon > 0 ? active_weapon : 1));
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    append_str(stat_buf, sizeof(stat_buf), " #");
    fmt_u32(num_buf, frame_count);
    append_str(stat_buf, sizeof(stat_buf), num_buf);
    draw_text_fmt1(dst, row_pixels, W, H, 388, 16, stat_buf, col_orange, 1);

    draw_text_fmt1(dst, row_pixels, W, H, 10, 456,
                   "DPAD:MOVE AFON:FIRE AEL:USE FN/PLAY:STRF DIAL:WPN MENU:ESC C3+C4:EXIT",
                   col_dim, 1);
}

void a1m2_draw_liveview_1024x682_xrgb8888(uint32_t *dst, uint32_t tick_ms)
{
    const uint32_t W = A1M2_LCD_PHYS_WIDTH;
    const uint32_t H = A1M2_LCD_PHYS_HEIGHT;

    /* Subtle dark studio-sensor gradient background */
    for (uint32_t y = 0; y < H; y++) {
        uint32_t *row = dst + (size_t)y * W;
        uint32_t v = 22U + (y * 26U) / H;
        uint32_t px = 0xFF000000U | ((v - 4U) << 16) | (v << 8) | (v + 10U);
        for (uint32_t x = 0; x < W; x++) row[x] = px;
    }

    /* Rule-of-thirds viewfinder grid */
    const uint32_t col_grid = 0xFF3E4858U;
    draw_rect_xrgb(dst, W, H, W / 3U, 64, 1, H - 128, col_grid);
    draw_rect_xrgb(dst, W, H, (2U * W) / 3U, 64, 1, H - 128, col_grid);
    draw_rect_xrgb(dst, W, H, 24, H / 3U, W - 48, 1, col_grid);
    draw_rect_xrgb(dst, W, H, 24, (2U * H) / 3U, W - 48, 1, col_grid);

    /* Center AF tracking box (blinks gently) */
    uint32_t af_col = ((tick_ms / 500U) & 1U) ? 0xFF42E06AU : 0xFF2FA852U;
    uint32_t bx = W / 2U - 64U, by = H / 2U - 48U;
    draw_rect_xrgb(dst, W, H, bx, by, 28, 3, af_col);
    draw_rect_xrgb(dst, W, H, bx, by, 3, 24, af_col);
    draw_rect_xrgb(dst, W, H, bx + 100, by, 28, 3, af_col);
    draw_rect_xrgb(dst, W, H, bx + 125, by, 3, 24, af_col);
    draw_rect_xrgb(dst, W, H, bx, by + 93, 28, 3, af_col);
    draw_rect_xrgb(dst, W, H, bx, by + 72, 3, 24, af_col);
    draw_rect_xrgb(dst, W, H, bx + 100, by + 93, 28, 3, af_col);
    draw_rect_xrgb(dst, W, H, bx + 125, by + 72, 3, 24, af_col);

    /* Top & bottom Sony Alpha Live View HUD bars */
    draw_rect_xrgb(dst, W, H, 0, 0, W, 56, 0xFF101318U);
    draw_rect_xrgb(dst, W, H, 0, H - 58, W, 58, 0xFF101318U);

    draw_text_xrgb(dst, W, H, 20, 18, "M", 0xFFFF8822U, 3);
    draw_text_xrgb(dst, W, H, 64, 20, "RAW  50M  3:2   AF-C   SLOT 1: [A:/]   BAT 96%", 0xFFE6ECF4U, 2);
    draw_text_xrgb(dst, W, H, 810, 20, "ILCE-1M2 4.00", 0xFFFF8822U, 2);

    draw_text_xrgb(dst, W, H, 22, H - 36, "1/250   F2.8   MM +0.0   ISO 400   AWB   STBY", 0xFFF2F5FAU, 2);

    /* Center prompt box */
    draw_rect_xrgb(dst, W, H, 212, 460, 600, 92, 0xFF12161EU);
    draw_rect_xrgb(dst, W, H, 212, 460, 600, 2, 0xFFFF7A26U);
    draw_rect_xrgb(dst, W, H, 212, 550, 600, 2, 0xFFFF7A26U);
    draw_text_xrgb(dst, W, H, 244, 480, "A1 II SIMULATED LIVE VIEW (PASS-THROUGH)", 0xFFFF8822U, 2);
    draw_text_xrgb(dst, W, H, 250, 514, "PRESS TAB (C3+C4) TO LAUNCH DOOM ON LCD", 0xFFE6ECF4U, 2);
}

void a1m2_draw_banner_640x480_grm_fmt2(uint32_t *dst, uint32_t row_pixels,
                                       const char *title, const char *line1, const char *line2)
{
    const uint32_t bg  = a1m2_pack_fmt2_abgr8888(16, 20, 28, 240);
    const uint32_t bdr = a1m2_pack_fmt2_abgr8888(255, 110, 32, 255);
    const uint32_t fg  = a1m2_pack_fmt2_abgr8888(240, 244, 248, 255);
    draw_rect_fmt2(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 40, 160, 560, 160, bg);
    draw_rect_fmt2(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 40, 160, 560, 3, bdr);
    draw_rect_fmt2(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 40, 317, 560, 3, bdr);
    if (title) draw_text_fmt2(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 64, 184, title, bdr, 2);
    if (line1) draw_text_fmt2(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 64, 232, line1, fg, 1);
    if (line2) draw_text_fmt2(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 64, 264, line2, fg, 1);
}

void a1m2_draw_banner_640x480_grm_fmt1(uint16_t *dst, uint32_t row_pixels,
                                       const char *title, const char *line1, const char *line2)
{
    const uint16_t bg  = a1m2_pack_fmt1_rgba4444(16, 20, 28, 240);
    const uint16_t bdr = a1m2_pack_fmt1_rgba4444(255, 110, 32, 255);
    const uint16_t fg  = a1m2_pack_fmt1_rgba4444(240, 244, 248, 255);
    draw_rect_fmt1(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 40, 160, 560, 160, bg);
    draw_rect_fmt1(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 40, 160, 560, 3, bdr);
    draw_rect_fmt1(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 40, 317, 560, 3, bdr);
    if (title) draw_text_fmt1(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 64, 184, title, bdr, 2);
    if (line1) draw_text_fmt1(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 64, 232, line1, fg, 1);
    if (line2) draw_text_fmt1(dst, row_pixels, A1M2_OSD_WIDTH, A1M2_OSD_HEIGHT, 64, 264, line2, fg, 1);
}
