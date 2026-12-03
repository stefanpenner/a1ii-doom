/*
 * doomgeneric_mac_sim.c — Native macOS 1024x682 Sony A1 II (ILCE-1M2) DOOM Simulator
 *
 * Shares the exact input state machine (a1m2_input_process_event) and 3x integer
 * scaler + Sony A1 II telemetry bezel (a1m2_blit_1024x682_xrgb8888 /
 * a1m2_draw_liveview_1024x682_xrgb8888) with the AArch64 camera runtime.
 *
 * Build via: ./build_mac_sim.sh  ->  build/doom_a1ii_sim
 */

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "a1m2_doom_shared.h"
#include "doomgeneric.h"
#include "doomkeys.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

/* ============================================================================
 * 1. Simulator State
 * ============================================================================ */

static SDL_Window   *s_window   = NULL;
static SDL_Renderer *s_renderer = NULL;
static SDL_Texture  *s_texture  = NULL;

static uint32_t      s_canvas[A1M2_LCD_PHYS_WIDTH * A1M2_LCD_PHYS_HEIGHT];

static a1m2_input_state_t s_input;

static int           s_headless        = 0;
static const char   *s_screenshot_path = NULL;
static const char   *s_record_raw_path = NULL;
static FILE         *s_record_fp       = NULL;
static int           s_target_frames   = 70;
static int           s_auto_start      = 0;
static int           s_demo_script     = 0;
static int           s_start_liveview  = 0;
static int           s_quit_requested  = 0;

static uint32_t      s_frame_count     = 0;
static uint32_t      s_fps_x10         = 350; /* 35.0 FPS initial estimate */
static uint32_t      s_fps_window_start_ms = 0;
static uint32_t      s_fps_window_frames   = 0;

/* Deterministic virtual monotonic clock used in headless (--screenshot) mode */
static uint32_t      s_virtual_ticks_ms = 1000U;

/* ============================================================================
 * 2. Minimal Built-In RGB PNG Writer (using zlib compress2 + crc32)
 * ============================================================================ */

static void write_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFU);
    p[1] = (uint8_t)((v >> 16) & 0xFFU);
    p[2] = (uint8_t)((v >> 8)  & 0xFFU);
    p[3] = (uint8_t)(v & 0xFFU);
}

static int write_png_chunk(FILE *fp, const char type[4], const uint8_t *data, uint32_t len)
{
    uint8_t len_be[4];
    uint8_t crc_be[4];
    write_be32(len_be, len);

    if (fwrite(len_be, 1, 4, fp) != 4) return -1;
    if (fwrite(type, 1, 4, fp) != 4) return -1;
    if (len > 0 && fwrite(data, 1, len, fp) != len) return -1;

    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, (const Bytef *)type, 4);
    if (len > 0) {
        crc = crc32(crc, (const Bytef *)data, len);
    }
    write_be32(crc_be, (uint32_t)crc);
    if (fwrite(crc_be, 1, 4, fp) != 4) return -1;
    return 0;
}

static int save_xrgb8888_png(const char *path, const uint32_t *xrgb, uint32_t w, uint32_t h)
{
    static const uint8_t PNG_SIG[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    size_t stride = 1U + (size_t)w * 3U;
    size_t raw_len = stride * (size_t)h;
    uint8_t *raw = (uint8_t *)malloc(raw_len);
    if (!raw) {
        fprintf(stderr, "[a1ii-sim] OOM allocating PNG raw buffer (%zu bytes)\n", raw_len);
        return -1;
    }

    for (uint32_t y = 0; y < h; y++) {
        uint8_t *dst_row = raw + (size_t)y * stride;
        const uint32_t *src_row = xrgb + (size_t)y * w;
        dst_row[0] = 0; /* PNG filter type 0 (None) */
        uint8_t *p = dst_row + 1;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t px = src_row[x];
            p[0] = (uint8_t)((px >> 16) & 0xFFU);
            p[1] = (uint8_t)((px >> 8)  & 0xFFU);
            p[2] = (uint8_t)(px & 0xFFU);
            p += 3;
        }
    }

    uLongf zcap = compressBound((uLong)raw_len);
    uint8_t *zbuf = (uint8_t *)malloc((size_t)zcap);
    if (!zbuf) {
        free(raw);
        fprintf(stderr, "[a1ii-sim] OOM allocating PNG zlib buffer\n");
        return -1;
    }

    uLongf zlen = zcap;
    int zrc = compress2((Bytef *)zbuf, &zlen, (const Bytef *)raw, (uLong)raw_len, Z_DEFAULT_COMPRESSION);
    free(raw);
    if (zrc != Z_OK) {
        free(zbuf);
        fprintf(stderr, "[a1ii-sim] zlib compress2 failed: %d\n", zrc);
        return -1;
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        free(zbuf);
        fprintf(stderr, "[a1ii-sim] failed to open '%s' for writing\n", path);
        return -1;
    }

    int rc = 0;
    if (fwrite(PNG_SIG, 1, sizeof(PNG_SIG), fp) != sizeof(PNG_SIG)) {
        rc = -1;
    }

    uint8_t ihdr[13];
    write_be32(ihdr + 0, w);
    write_be32(ihdr + 4, h);
    ihdr[8]  = 8; /* bit depth */
    ihdr[9]  = 2; /* color type: Truecolour RGB */
    ihdr[10] = 0; /* compression */
    ihdr[11] = 0; /* filter */
    ihdr[12] = 0; /* interlace */

    if (rc == 0) rc = write_png_chunk(fp, "IHDR", ihdr, sizeof(ihdr));
    if (rc == 0) rc = write_png_chunk(fp, "IDAT", zbuf, (uint32_t)zlen);
    if (rc == 0) rc = write_png_chunk(fp, "IEND", NULL, 0);

    fclose(fp);
    free(zbuf);
    return rc;
}

/* ============================================================================
 * 3. Keyboard -> Exact Sony A1 II Hardware Event ID Translation
 * ============================================================================ */

static void inject_c3_c4_toggle_chord(void)
{
    a1m2_input_process_event(&s_input, A1M2_EVT_C3_ON);
    a1m2_input_process_event(&s_input, A1M2_EVT_DELETE_ON);
    a1m2_input_process_event(&s_input, A1M2_EVT_DELETE_OFF);
    a1m2_input_process_event(&s_input, A1M2_EVT_C3_OFF);
}

static void handle_sdl_key(const SDL_KeyboardEvent *kev, int pressed)
{
    if (pressed && kev->repeat) {
        return; /* ignore OS auto-repeat; Doom handles held keys natively */
    }

    SDL_Keycode sym = kev->keysym.sym;
    Uint16 mod = kev->keysym.mod;

    /* Cmd+Q exits simulator cleanly on macOS */
    if (pressed && sym == SDLK_q && (mod & KMOD_GUI)) {
        s_quit_requested = 1;
        return;
    }

    /* Tab injects exact Sony A1 II C3+C4 toggle chord */
    if (sym == SDLK_TAB) {
        if (pressed) {
            inject_c3_c4_toggle_chord();
        }
        return;
    }

    /* Direct weapon keys 1..7 when DOOM is active */
    if (sym >= SDLK_1 && sym <= SDLK_7) {
        if (a1m2_input_is_active(&s_input)) {
            int wpn = (int)(sym - SDLK_0);
            if (pressed) {
                s_input.current_weapon = wpn;
            }
            a1m2_input_push_doom_key(&s_input, pressed, (unsigned char)('0' + wpn));
        }
        return;
    }

    /* Dial detents ([ / ]) fire on press only */
    if (sym == SDLK_LEFTBRACKET) {
        if (pressed) a1m2_input_process_event(&s_input, A1M2_EVT_WHEEL2_LEFT);
        return;
    }
    if (sym == SDLK_RIGHTBRACKET) {
        if (pressed) a1m2_input_process_event(&s_input, A1M2_EVT_WHEEL2_RIGHT);
        return;
    }

    uint32_t evt = 0;
    switch (sym) {
        /* Control Wheel D-Pad */
        case SDLK_UP:     evt = pressed ? A1M2_EVT_UP_ON     : A1M2_EVT_UP_OFF;     break;
        case SDLK_DOWN:   evt = pressed ? A1M2_EVT_DOWN_ON   : A1M2_EVT_DOWN_OFF;   break;
        case SDLK_LEFT:   evt = pressed ? A1M2_EVT_LEFT_ON   : A1M2_EVT_LEFT_OFF;   break;
        case SDLK_RIGHT:  evt = pressed ? A1M2_EVT_RIGHT_ON  : A1M2_EVT_RIGHT_OFF;  break;

        /* Multi-Selector Joystick Up/Down (W/S) */
        case SDLK_w:      evt = pressed ? A1M2_EVT_JOY_UP_ON   : A1M2_EVT_JOY_UP_OFF;   break;
        case SDLK_s:      evt = pressed ? A1M2_EVT_JOY_DOWN_ON : A1M2_EVT_JOY_DOWN_OFF; break;

        /* Strafe Left (Fn) / Strafe Right (Playback) */
        case SDLK_q:
        case SDLK_a:      evt = pressed ? A1M2_EVT_FN_ON     : A1M2_EVT_FN_OFF;     break;
        case SDLK_d:      evt = pressed ? A1M2_EVT_PLAY_ON   : A1M2_EVT_PLAY_OFF;   break;

        /* Fire (AF-ON) */
        case SDLK_SPACE:
        case SDLK_f:      evt = pressed ? A1M2_EVT_AFON_ON   : A1M2_EVT_AFON_OFF;   break;

        /* Center Enter/Fire */
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
                          evt = pressed ? A1M2_EVT_CENTER_ON : A1M2_EVT_CENTER_OFF; break;

        /* Use / Open Door (AEL) */
        case SDLK_e:      evt = pressed ? A1M2_EVT_AEL_ON    : A1M2_EVT_AEL_OFF;    break;

        /* Run (C5 front button) */
        case SDLK_LSHIFT:
        case SDLK_RSHIFT: evt = pressed ? A1M2_EVT_C5_ON     : A1M2_EVT_C5_OFF;     break;

        /* Menu / Escape */
        case SDLK_ESCAPE:
        case SDLK_m:      evt = pressed ? A1M2_EVT_MENU_ON   : A1M2_EVT_MENU_OFF;   break;

        /* Confirm 'y' (C4/Delete without C3) */
        case SDLK_y:      evt = pressed ? A1M2_EVT_DELETE_ON : A1M2_EVT_DELETE_OFF; break;

        default:
            return;
    }

    a1m2_input_process_event(&s_input, evt);
}

static void pump_sdl_events(void)
{
    if (s_headless) {
        return;
    }

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) {
            s_quit_requested = 1;
        } else if (e.type == SDL_KEYDOWN) {
            handle_sdl_key(&e.key, 1);
        } else if (e.type == SDL_KEYUP) {
            handle_sdl_key(&e.key, 0);
        }
    }
}

/* ============================================================================
 * 4. Frame Rendering & Presentation
 * ============================================================================ */

static void update_fps_counter(void)
{
    uint32_t now = DG_GetTicksMs();
    s_fps_window_frames++;
    if (s_fps_window_start_ms == 0U) {
        s_fps_window_start_ms = now;
        return;
    }
    uint32_t elapsed = now - s_fps_window_start_ms;
    if (elapsed >= 500U) {
        s_fps_x10 = (uint32_t)(((uint64_t)s_fps_window_frames * 10000ULL) / (uint64_t)elapsed);
        s_fps_window_start_ms = now;
        s_fps_window_frames = 0;
    }
}

static void present_canvas(void)
{
    if (s_headless || !s_renderer || !s_texture) {
        return;
    }

    SDL_UpdateTexture(s_texture, NULL, s_canvas, (int)(A1M2_LCD_PHYS_WIDTH * sizeof(uint32_t)));
    SDL_RenderClear(s_renderer);
    SDL_RenderCopy(s_renderer, s_texture, NULL, NULL);
    SDL_RenderPresent(s_renderer);
}

static void shutdown_sdl(void)
{
    if (s_headless) {
        return;
    }
    if (s_texture)  { SDL_DestroyTexture(s_texture);   s_texture  = NULL; }
    if (s_renderer) { SDL_DestroyRenderer(s_renderer); s_renderer = NULL; }
    if (s_window)   { SDL_DestroyWindow(s_window);     s_window   = NULL; }
    SDL_Quit();
}

/* ============================================================================
 * 5. doomgeneric Platform Callbacks
 * ============================================================================ */

void DG_Init(void)
{
    memset(s_canvas, 0, sizeof(s_canvas));
    s_fps_window_start_ms = DG_GetTicksMs();

    if (s_headless) {
        return;
    }

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "[a1ii-sim] SDL_Init failed: %s\n", SDL_GetError());
        exit(1);
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

    s_window = SDL_CreateWindow("Sony A1 II (ILCE-1M2) — DOOM Simulator (1024x682)",
                                SDL_WINDOWPOS_CENTERED,
                                SDL_WINDOWPOS_CENTERED,
                                (int)A1M2_LCD_PHYS_WIDTH,
                                (int)A1M2_LCD_PHYS_HEIGHT,
                                SDL_WINDOW_SHOWN);
    if (!s_window) {
        fprintf(stderr, "[a1ii-sim] SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        exit(1);
    }

    s_renderer = SDL_CreateRenderer(s_window, -1,
                                    SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!s_renderer) {
        s_renderer = SDL_CreateRenderer(s_window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!s_renderer) {
        fprintf(stderr, "[a1ii-sim] SDL_CreateRenderer failed: %s\n", SDL_GetError());
        shutdown_sdl();
        exit(1);
    }

    SDL_RenderSetLogicalSize(s_renderer, (int)A1M2_LCD_PHYS_WIDTH, (int)A1M2_LCD_PHYS_HEIGHT);

    s_texture = SDL_CreateTexture(s_renderer,
                                  SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING,
                                  (int)A1M2_LCD_PHYS_WIDTH,
                                  (int)A1M2_LCD_PHYS_HEIGHT);
    if (!s_texture) {
        fprintf(stderr, "[a1ii-sim] SDL_CreateTexture failed: %s\n", SDL_GetError());
        shutdown_sdl();
        exit(1);
    }
}

void DG_DrawFrame(void)
{
    s_frame_count++;
    update_fps_counter();

    if (a1m2_input_is_active(&s_input)) {
        a1m2_blit_1024x682_xrgb8888(s_canvas,
                                    (const uint32_t *)DG_ScreenBuffer,
                                    s_frame_count,
                                    s_fps_x10,
                                    s_input.current_weapon);
    } else {
        a1m2_draw_liveview_1024x682_xrgb8888(s_canvas, DG_GetTicksMs());
    }

    present_canvas();
    pump_sdl_events();
}

void DG_SleepMs(uint32_t ms)
{
    if (s_headless) {
        s_virtual_ticks_ms += (ms > 0U ? ms : 1U);
        return;
    }
    SDL_Delay(ms);
}

uint32_t DG_GetTicksMs(void)
{
    if (s_headless) {
        return s_virtual_ticks_ms;
    }
    /* Offset by +1000 so Doom's i_timer.c basetime check (basetime == 0) never re-triggers */
    return SDL_GetTicks() + 1000U;
}

int DG_GetKey(int *pressed, unsigned char *doomKey)
{
    return a1m2_input_pop_doom_key(&s_input, pressed, doomKey);
}

void DG_SetWindowTitle(const char *title)
{
    if (!s_headless && s_window && title) {
        char full[256];
        snprintf(full, sizeof(full), "Sony A1 II (1024x682) — %s", title);
        SDL_SetWindowTitle(s_window, full);
    }
}

/* ============================================================================
 * 6. Auto-Start Script (for Headless Gameplay Verification)
 * ============================================================================ */

static void apply_auto_start_script(int tick)
{
    if (s_demo_script) {
        /* Rich showcase demo: Live View -> C3+C4 -> Title -> E1M1 -> Move/Turn/Fire -> Live View */
        if (tick == 30) {
            inject_c3_c4_toggle_chord();
        }
        if (!a1m2_input_is_active(&s_input)) {
            return;
        }
        if (tick == 55 || tick == 70 || tick == 85 || tick == 100) {
            a1m2_input_process_event(&s_input, A1M2_EVT_CENTER_ON);
        } else if (tick == 57 || tick == 72 || tick == 87 || tick == 102) {
            a1m2_input_process_event(&s_input, A1M2_EVT_CENTER_OFF);
        }
        if (tick == 120) a1m2_input_process_event(&s_input, A1M2_EVT_UP_ON);
        if (tick == 165) a1m2_input_process_event(&s_input, A1M2_EVT_UP_OFF);
        if (tick == 150) a1m2_input_process_event(&s_input, A1M2_EVT_RIGHT_ON);
        if (tick == 170) a1m2_input_process_event(&s_input, A1M2_EVT_RIGHT_OFF);
        if (tick == 175) a1m2_input_process_event(&s_input, A1M2_EVT_AFON_ON);
        if (tick == 180) a1m2_input_process_event(&s_input, A1M2_EVT_AFON_OFF);
        if (tick == 192) a1m2_input_process_event(&s_input, A1M2_EVT_AFON_ON);
        if (tick == 197) a1m2_input_process_event(&s_input, A1M2_EVT_AFON_OFF);
        if (tick == 205) a1m2_input_process_event(&s_input, A1M2_EVT_LEFT_ON);
        if (tick == 228) a1m2_input_process_event(&s_input, A1M2_EVT_LEFT_OFF);
        if (tick == 232) a1m2_input_process_event(&s_input, A1M2_EVT_UP_ON);
        if (tick == 265) a1m2_input_process_event(&s_input, A1M2_EVT_UP_OFF);
        if (tick == 275) {
            inject_c3_c4_toggle_chord();
        }
        return;
    }

    if (!s_auto_start || !a1m2_input_is_active(&s_input)) {
        return;
    }

    /* Press Center (Enter+Fire) at ticks 20, 35, 50, 65:
     *   20: Title screen -> Open Main Menu
     *   35: Main Menu    -> New Game
     *   50: Episode Menu -> Episode 1
     *   65: Skill Menu   -> Hurt Me Plenty -> E1M1 3D gameplay
     */
    if (tick == 20 || tick == 35 || tick == 50 || tick == 65) {
        a1m2_input_process_event(&s_input, A1M2_EVT_CENTER_ON);
    } else if (tick == 22 || tick == 37 || tick == 52 || tick == 67) {
        a1m2_input_process_event(&s_input, A1M2_EVT_CENTER_OFF);
    }

    /* Walk forward briefly once in E1M1 */
    if (tick == 80) {
        a1m2_input_process_event(&s_input, A1M2_EVT_UP_ON);
    } else if (tick == 105) {
        a1m2_input_process_event(&s_input, A1M2_EVT_UP_OFF);
    }
}

/* ============================================================================
 * 7. CLI Parsing, IWAD Auto-Detection & Main Loop
 * ============================================================================ */

static void print_usage(const char *prog)
{
    printf("Usage: %s [simulator options] [doom options...]\n"
           "\n"
           "Simulator options:\n"
           "  --screenshot <out.png>  Run headless and save 1024x682 RGB PNG\n"
           "  --frames <N>            Frames/ticks before screenshot exit (default: 70)\n"
           "  --auto-start            Auto-press Center (A1M2_EVT_CENTER) to enter E1M1\n"
           "  --start-liveview        Start in simulated Sony A1 II Live View pass-through\n"
           "  -h, --help              Show this help\n"
           "\n"
           "Interactive controls (routed through Sony A1 II hardware event IDs):\n"
           "  Arrows / W,S     Move & turn (D-Pad / Multi-Selector)\n"
           "  Q,A / D          Strafe Left (Fn) / Strafe Right (Play)\n"
           "  Space / F        Fire (AF-ON)\n"
           "  Return           Enter / Fire (Center)\n"
           "  E                Use / Open Door (AEL)\n"
           "  Shift            Run (C5)\n"
           "  Esc / M          Menu / Escape (MENU)\n"
           "  [ / ]            Cycle weapon (Front dial)\n"
           "  1..7             Select weapon directly\n"
           "  Y                Confirm prompt (C4/Delete)\n"
           "  Tab              Toggle Live View <-> DOOM (exact C3+C4 chord)\n"
           "  Cmd+Q            Quit simulator\n",
           prog);
}

static const char *autodetect_iwad(void)
{
    static const char *const candidates[] = {
        "/Users/stef/src/ArcaneLantern/a1ii-work/freedoom1.wad",
        "./freedoom1.wad",
        "./doom1.wad",
        "./doom.wad",
        NULL
    };
    for (int i = 0; candidates[i] != NULL; i++) {
        if (access(candidates[i], R_OK) == 0) {
            return candidates[i];
        }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    char **doom_argv = (char **)calloc((size_t)argc + 8U, sizeof(char *));
    if (!doom_argv) {
        fprintf(stderr, "[a1ii-sim] OOM allocating argv\n");
        return 1;
    }

    int doom_argc = 0;
    int has_iwad = 0;
    int has_nogui = 0;
    int has_config = 0;
    doom_argv[doom_argc++] = argv[0];

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--screenshot") == 0 && (i + 1) < argc) {
            s_screenshot_path = argv[++i];
            s_headless = 1;
        } else if (strcmp(argv[i], "--record-raw") == 0 && (i + 1) < argc) {
            s_record_raw_path = argv[++i];
            s_headless = 1;
        } else if (strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) {
            s_target_frames = atoi(argv[++i]);
            if (s_target_frames < 1) s_target_frames = 1;
        } else if (strcmp(argv[i], "--auto-start") == 0) {
            s_auto_start = 1;
        } else if (strcmp(argv[i], "--demo-script") == 0) {
            s_demo_script = 1;
            s_start_liveview = 1;
        } else if (strcmp(argv[i], "--start-liveview") == 0) {
            s_start_liveview = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            free(doom_argv);
            return 0;
        } else {
            if (strcmp(argv[i], "-iwad") == 0) {
                has_iwad = 1;
            } else if (strcmp(argv[i], "-nogui") == 0) {
                has_nogui = 1;
            } else if (strcmp(argv[i], "-config") == 0) {
                has_config = 1;
            }
            doom_argv[doom_argc++] = argv[i];
        }
    }

    if (!has_iwad) {
        const char *found = autodetect_iwad();
        if (found) {
            doom_argv[doom_argc++] = (char *)"-iwad";
            doom_argv[doom_argc++] = (char *)found;
        }
    }
    if (!has_nogui) {
        doom_argv[doom_argc++] = (char *)"-nogui";
    }
    if (!has_config) {
        doom_argv[doom_argc++] = (char *)"-config";
        doom_argv[doom_argc++] = (char *)"/tmp/doom_a1ii_sim.cfg";
    }
    doom_argv[doom_argc] = NULL;

    if (s_record_raw_path) {
        s_record_fp = fopen(s_record_raw_path, "wb");
        if (!s_record_fp) {
            fprintf(stderr, "[a1ii-sim] failed to open '%s' for raw recording\n", s_record_raw_path);
            free(doom_argv);
            return 1;
        }
    }

    a1m2_input_init(&s_input, s_start_liveview ? 0 : 1);

    doomgeneric_Create(doom_argc, doom_argv);

    for (int tick = 1; !s_quit_requested; tick++) {
        if (s_headless) {
            s_virtual_ticks_ms += 29U; /* exact ~35 Hz tic step */
        }

        apply_auto_start_script(tick);

        if (a1m2_input_is_active(&s_input)) {
            doomgeneric_Tick();
        } else {
            /* Simulated Sony A1 II Live View pass-through (Doom paused) */
            s_frame_count++;
            a1m2_draw_liveview_1024x682_xrgb8888(s_canvas, DG_GetTicksMs());
            present_canvas();
            pump_sdl_events();
            if (!s_headless) {
                SDL_Delay(16);
            }
        }

        if (s_record_fp) {
            fwrite(s_canvas, sizeof(uint32_t), A1M2_LCD_PHYS_WIDTH * A1M2_LCD_PHYS_HEIGHT, s_record_fp);
        }

        if (s_headless && tick >= s_target_frames) {
            if (s_screenshot_path) {
                int rc = save_xrgb8888_png(s_screenshot_path,
                                           s_canvas,
                                           A1M2_LCD_PHYS_WIDTH,
                                           A1M2_LCD_PHYS_HEIGHT);
                if (rc != 0) {
                    fprintf(stderr, "[a1ii-sim] ERROR: failed to write screenshot '%s'\n",
                            s_screenshot_path);
                    if (s_record_fp) fclose(s_record_fp);
                    free(doom_argv);
                    return 1;
                }
                printf("[a1ii-sim] Saved %ux%u PNG -> %s (ticks=%d, frames=%u, active=%d)\n",
                       A1M2_LCD_PHYS_WIDTH,
                       A1M2_LCD_PHYS_HEIGHT,
                       s_screenshot_path,
                       tick,
                       s_frame_count,
                       a1m2_input_is_active(&s_input));
            }
            break;
        }
    }

    if (s_record_fp) {
        fclose(s_record_fp);
    }
    shutdown_sdl();
    free(doom_argv);
    return 0;
}
