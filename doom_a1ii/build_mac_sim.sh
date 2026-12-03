#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DG_DIR="${SCRIPT_DIR}/third_party/doomgeneric/doomgeneric"
INC_DIR="${SCRIPT_DIR}/include"
SRC_DIR="${SCRIPT_DIR}/src"
BUILD_DIR="${SCRIPT_DIR}/build"
OBJ_DIR="${BUILD_DIR}/obj_mac_sim"
OUT_BIN="${BUILD_DIR}/doom_a1ii_sim"

mkdir -p "${OBJ_DIR}"

if ! command -v pkg-config >/dev/null 2>&1; then
    echo "ERROR: pkg-config not found (install via Homebrew: brew install pkg-config sdl2)" >&2
    exit 1
fi

SDL_CFLAGS="$(pkg-config --cflags sdl2)"
SDL_LIBS="$(pkg-config --libs sdl2)"

CC="${CC:-clang}"
COMMON_DEFS="-DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200"
DG_CFLAGS="-O2 -Wall ${COMMON_DEFS} -I${DG_DIR}"
SIM_CFLAGS="-O2 -Wall -Wextra ${COMMON_DEFS} -I${INC_DIR} -I${DG_DIR} ${SDL_CFLAGS}"

# Exact 80 core doomgeneric source files (no platform backend or SDL_mixer audio)
DOOM_CORE_SRCS=(
    dummy.c am_map.c doomdef.c doomstat.c dstrings.c d_event.c d_items.c
    d_iwad.c d_loop.c d_main.c d_mode.c d_net.c f_finale.c f_wipe.c g_game.c
    hu_lib.c hu_stuff.c info.c i_cdmus.c i_endoom.c i_joystick.c i_scale.c
    i_sound.c i_system.c i_timer.c memio.c m_argv.c m_bbox.c m_cheat.c
    m_config.c m_controls.c m_fixed.c m_menu.c m_misc.c m_random.c
    p_ceilng.c p_doors.c p_enemy.c p_floor.c p_inter.c p_lights.c p_map.c
    p_maputl.c p_mobj.c p_plats.c p_pspr.c p_saveg.c p_setup.c p_sight.c
    p_spec.c p_switch.c p_telept.c p_tick.c p_user.c r_bsp.c r_data.c
    r_draw.c r_main.c r_plane.c r_segs.c r_sky.c r_things.c sha1.c sounds.c
    statdump.c st_lib.c st_stuff.c s_sound.c tables.c v_video.c wi_stuff.c
    w_checksum.c w_file.c w_main.c w_wad.c z_zone.c w_file_stdc.c i_input.c
    i_video.c doomgeneric.c
)

echo "[build_mac_sim] Compiling ${#DOOM_CORE_SRCS[@]} doomgeneric core files..."
OBJS=()
for src in "${DOOM_CORE_SRCS[@]}"; do
    src_path="${DG_DIR}/${src}"
    obj_path="${OBJ_DIR}/${src%.c}.o"
    OBJS+=("${obj_path}")
    if [[ ! -f "${obj_path}" || "${src_path}" -nt "${obj_path}" ]]; then
        ${CC} ${DG_CFLAGS} -c "${src_path}" -o "${obj_path}"
    fi
done

echo "[build_mac_sim] Compiling a1m2_doom_shared.c..."
SHARED_OBJ="${OBJ_DIR}/a1m2_doom_shared.o"
${CC} ${SIM_CFLAGS} -c "${SRC_DIR}/a1m2_doom_shared.c" -o "${SHARED_OBJ}"
OBJS+=("${SHARED_OBJ}")

echo "[build_mac_sim] Compiling doomgeneric_mac_sim.c..."
SIM_OBJ="${OBJ_DIR}/doomgeneric_mac_sim.o"
${CC} ${SIM_CFLAGS} -c "${SRC_DIR}/doomgeneric_mac_sim.c" -o "${SIM_OBJ}"
OBJS+=("${SIM_OBJ}")

echo "[build_mac_sim] Linking ${OUT_BIN}..."
${CC} -O2 -Wall "${OBJS[@]}" -o "${OUT_BIN}" ${SDL_LIBS} -lz -lm

echo "[build_mac_sim] Done: ${OUT_BIN} ($(wc -c < "${OUT_BIN}" | tr -d ' ') bytes)"
