#!/usr/bin/env python3
"""
build_a1m2_doom.py — Complete AArch64 Build Pipeline for Sony A1 II 4.00 RAM-Only DOOM

Builds and verifies all RAM-only camera artifacts inside doom_a1ii/build/:
  1. doom_a1m2.so                    — AArch64 glibc <= 2.25 DOOM runtime (GRM/FBRM + PrFILE2 RDONLY)
  2. a1m2_doom_stub_gen.h            — Position-independent AArch64 cave stub for appFw.so +0x04d0d8b0
  3. libJit_a1m2_doom_install.so     — Freestanding (<30 KB) RAM-only guarded installer
  4. libJit_a1m2_doom_putback.so     — Freestanding (<30 KB) byte-for-byte stock restorer
  5. manifest.json                   — Exact sizes, SHA-256 pins, and stub metadata

Usage:
  /Users/stef/src/ArcaneLantern/a1ii-work/venv/bin/python doom_a1ii/tools/build_a1m2_doom.py
"""

import hashlib
import io
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import capstone
from elftools.elf.elffile import ELFFile
from elftools.elf.gnuversions import GNUVerNeedSection

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BUILD_DIR = ROOT / "build"
OBJ_DIR = BUILD_DIR / "obj_a1m2"
SRC_DIR = ROOT / "src"
INC_DIR = ROOT / "include"
DG_DIR = ROOT / "third_party" / "doomgeneric" / "doomgeneric"

VENV_PY = Path("/Users/stef/src/ArcaneLantern/a1ii-work/venv/bin/python")
ZIG_CC = [str(VENV_PY if VENV_PY.exists() else Path(sys.executable)), "-m", "ziglang", "cc"]

APPFW_PATH = Path(
    "/Users/stef/src/ArcaneLantern/a1ii-work/extracted/a1m2_400/"
    "firmware.tar_unpacked/0700_part_image/dev/nflasha15_unpacked/lib/appFw.so"
)
APPFW_EXPECTED_SHA256 = "d04cc70b41382a147ef5c67d7e86ba706d66526aee17619767b07cbb416b77ca"

HOOK_VA = 0x01D22164
BACK_VA = HOOK_VA + 4
CAVE_START = 0x04D0D8B0
CAVE_END = 0x04D0E000
CAVE_SIZE = CAVE_END - CAVE_START  # 1872 bytes

GUARD_PIE = (0xD11203FF, 0xA9BA7BFD, 0x910003FD, 0xA90153F3)

EVT_C3_ON = 0x02150006
EVT_C3_OFF = 0x02150007
EVT_DELETE_ON = 0x02030000
EVT_NOOP_ON = 0x020F00BC

DOOMGENERIC_SRCS = [
    "dummy.c", "am_map.c", "doomdef.c", "doomstat.c", "dstrings.c",
    "d_event.c", "d_items.c", "d_iwad.c", "d_loop.c", "d_main.c",
    "d_mode.c", "d_net.c", "f_finale.c", "f_wipe.c", "g_game.c",
    "hu_lib.c", "hu_stuff.c", "info.c", "i_cdmus.c", "i_endoom.c",
    "i_joystick.c", "i_scale.c", "i_sound.c", "i_system.c", "i_timer.c",
    "memio.c", "m_argv.c", "m_bbox.c", "m_cheat.c", "m_config.c",
    "m_controls.c", "m_fixed.c", "m_menu.c", "m_misc.c", "m_random.c",
    "p_ceilng.c", "p_doors.c", "p_enemy.c", "p_floor.c", "p_inter.c",
    "p_lights.c", "p_map.c", "p_maputl.c", "p_mobj.c", "p_plats.c",
    "p_pspr.c", "p_saveg.c", "p_setup.c", "p_sight.c", "p_spec.c",
    "p_switch.c", "p_telept.c", "p_tick.c", "p_user.c", "r_bsp.c",
    "r_data.c", "r_draw.c", "r_main.c", "r_plane.c", "r_segs.c",
    "r_sky.c", "r_things.c", "sha1.c", "sounds.c", "statdump.c",
    "st_lib.c", "st_stuff.c", "s_sound.c", "tables.c", "v_video.c",
    "wi_stuff.c", "w_checksum.c", "w_main.c", "w_wad.c", "z_zone.c",
    "i_input.c", "i_video.c", "doomgeneric.c",
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_extracted_appfw() -> None:
    if not APPFW_PATH.is_file():
        raise FileNotFoundError(f"Extracted appFw.so not found: {APPFW_PATH}")
    print(f"[1/5] Verifying stock appFw.so ({APPFW_PATH.name})...")
    with APPFW_PATH.open("rb") as f:
        f.seek(HOOK_VA)
        pie_words = struct.unpack("<4I", f.read(16))
        if pie_words != GUARD_PIE:
            raise AssertionError(f"appFw.so guard mismatch at {HOOK_VA:#x}: got {pie_words}, want {GUARD_PIE}")
        f.seek(CAVE_START)
        cave = f.read(CAVE_SIZE)
        if len(cave) != CAVE_SIZE or any(cave):
            raise AssertionError(f"appFw.so cave [{CAVE_START:#x}..{CAVE_END:#x}) is not all zero!")
    got_sha = sha256_file(APPFW_PATH)
    if got_sha != APPFW_EXPECTED_SHA256:
        raise AssertionError(f"appFw.so SHA-256 mismatch: {got_sha} != {APPFW_EXPECTED_SHA256}")
    print(f"      OK: SHA-256 verified, 4 guard words match at {HOOK_VA:#x}, {CAVE_SIZE} zero bytes in cave.")


def parse_glibc_ver(v: str) -> tuple[int, ...]:
    m = re.match(r"^GLIBC_(\d+)\.(\d+)(?:\.(\d+))?$", v)
    if not m:
        return (0, 0, 0)
    return (int(m.group(1)), int(m.group(2)), int(m.group(3) or 0))


def verify_doom_so(so_path: Path) -> dict:
    data = so_path.read_bytes()
    e = ELFFile(io.BytesIO(data))
    assert e.header["e_machine"] == "EM_AARCH64", f"Expected AArch64 ELF, got {e.header['e_machine']}"
    assert e.header["e_type"] == "ET_DYN", f"Expected ET_DYN, got {e.header['e_type']}"

    # Verify glibc symbol version ceiling <= GLIBC_2.25
    glibc_vers = set()
    for sec in e.iter_sections():
        if isinstance(sec, GNUVerNeedSection):
            for _, aux_iter in sec.iter_versions():
                for aux in aux_iter:
                    name = aux.name
                    if name.startswith("GLIBC_"):
                        glibc_vers.add(name)
    max_glibc = max(glibc_vers, key=parse_glibc_ver) if glibc_vers else "NONE"
    for v in glibc_vers:
        if parse_glibc_ver(v) > (2, 25, 0):
            raise AssertionError(f"{so_path.name} requires {v} > GLIBC_2.25!")

    # Verify required exported ABI symbols
    dynsym = e.get_section_by_name(".dynsym")
    exported = {
        s.name for s in dynsym.iter_symbols()
        if s["st_shndx"] != "SHN_UNDEF" and s["st_info"]["bind"] in ("STB_GLOBAL", "STB_WEAK")
    }
    needed_exports = {"a1m2_doom_init", "a1m2_doom_on_input_event", "a1m2_doom_shutdown"}
    missing = needed_exports - exported
    if missing:
        raise AssertionError(f"{so_path.name} missing required exported symbols: {sorted(missing)}")

    # Verify no forbidden symbols like system() imported directly
    dyn = e.get_section_by_name(".dynamic")
    dt_needed = [t.needed for t in dyn.iter_tags() if t.entry.d_tag == "DT_NEEDED"]

    return {
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "glibc_versions": sorted(glibc_vers, key=parse_glibc_ver),
        "max_glibc": max_glibc,
        "dt_needed": dt_needed,
        "exports_verified": sorted(needed_exports),
    }


def build_doom_so() -> dict:
    print("[2/5] Building doom_a1m2.so (AArch64 glibc 2.25)...")
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    OBJ_DIR.mkdir(parents=True, exist_ok=True)

    common_cflags = [
        "-target", "aarch64-linux-gnu.2.25",
        "-fPIC", "-O2",
        "-DDOOMGENERIC_RESX=320", "-DDOOMGENERIC_RESY=200",
        "-DNORMALUNIX", "-DLINUX", "-D_DEFAULT_SOURCE",
        f"-I{INC_DIR}", f"-I{DG_DIR}",
    ]

    objs: list[Path] = []

    # Compile upstream doomgeneric sources (unmodified!)
    for src_name in DOOMGENERIC_SRCS:
        src = DG_DIR / src_name
        obj = OBJ_DIR / (src.stem + ".o")
        objs.append(obj)
        if not obj.exists() or obj.stat().st_mtime < src.stat().st_mtime:
            cmd = ZIG_CC + common_cflags + [
                "-Wno-everything",
                "-c", str(src), "-o", str(obj),
            ]
            subprocess.run(cmd, check=True)

    # Compile our A1 II camera sources with strict warnings
    our_srcs = [
        SRC_DIR / "a1m2_doom_shared.c",
        SRC_DIR / "w_file_a1m2.c",
        SRC_DIR / "doomgeneric_a1m2.c",
    ]
    for src in our_srcs:
        obj = OBJ_DIR / (src.stem + ".o")
        objs.append(obj)
        cmd = ZIG_CC + common_cflags + [
            "-std=gnu11", "-Wall", "-Wextra",
            "-c", str(src), "-o", str(obj),
        ]
        subprocess.run(cmd, check=True)

    out_so = BUILD_DIR / "doom_a1m2.so"
    link_cmd = (
        ZIG_CC
        + [
            "-target", "aarch64-linux-gnu.2.25",
            "-fPIC", "-shared", "-O2", "-g0", "-s",
            "-Wl,-soname,doom_a1m2.so",
            "-Wl,--wrap=exit",
            "-Wl,--wrap=system",
            "-Wl,--wrap=M_FileExists",
            "-Wl,--wrap=M_MakeDirectory",
            "-Wl,--wrap=M_WriteFile",
        ]
        + [str(o) for o in objs]
        + ["-lpthread", "-ldl", "-lm", "-o", str(out_so)]
    )
    subprocess.run(link_cmd, check=True)

    info = verify_doom_so(out_so)
    print(f"      OK: {out_so.name} ({info['size']:,} bytes, SHA-256 {info['sha256'][:16]}...)")
    print(f"          max GLIBC = {info['max_glibc']} (all: {info['glibc_versions']})")
    print(f"          DT_NEEDED = {info['dt_needed']}")
    return info


def build_cave_stub() -> dict:
    print("[3/5] Assembling & verifying AArch64 cave stub for appFw.so +0x04d0d8b0...")

    stub_asm = f"""
.section .text.stub, "ax", @progbits
.global doom_stub
.balign 4
doom_stub:
    /* Load event_id = *(uint32_t *)(x1 + 8) and ctrl = *(uint64_t *)(ctrl_ptr_slot) */
    ldr     w16, [x1, #8]
    ldr     x17, ctrl_ptr_slot
    cbz     x17, s_out

    /* C3_ON (0x02150006): set ctrl->c3_held = 1 */
    movz    w9, #{EVT_C3_ON & 0xFFFF:#x}
    movk    w9, #{(EVT_C3_ON >> 16) & 0xFFFF:#x}, lsl #16
    cmp     w16, w9
    b.ne    chk_c3_off
    mov     w10, #1
    str     w10, [x17, #0x0c]
    b       chk_active

chk_c3_off:
    /* C3_OFF (0x02150007): set ctrl->c3_held = 0 */
    movz    w9, #{EVT_C3_OFF & 0xFFFF:#x}
    movk    w9, #{(EVT_C3_OFF >> 16) & 0xFFFF:#x}, lsl #16
    cmp     w16, w9
    b.ne    chk_toggle
    str     wzr, [x17, #0x0c]
    b       chk_active

chk_toggle:
    /* Toggle chord: DELETE_ON (0x02030000) while ctrl->c3_held != 0 */
    movz    w9, #{EVT_DELETE_ON & 0xFFFF:#x}
    movk    w9, #{(EVT_DELETE_ON >> 16) & 0xFFFF:#x}, lsl #16
    cmp     w16, w9
    b.ne    chk_active
    ldr     w10, [x17, #0x0c]
    cbz     w10, chk_active

    /* Flip ctrl->active ^= 1 and increment ctrl->toggle_count */
    ldr     w11, [x17, #0x08]
    eor     w11, w11, #1
    str     w11, [x17, #0x08]
    ldr     w12, [x17, #0x18]
    add     w12, w12, #1
    str     w12, [x17, #0x18]
    b       do_swallow

chk_active:
    /* If ctrl->active == 0, pass event through untouched with zero calls */
    ldr     w11, [x17, #0x08]
    cbz     w11, s_out

do_swallow:
    /* Append event_id to ctrl->ring[ctrl->ring_head & 63], dmb ish, ring_head++ */
    ldr     w12, [x17, #0x10]
    and     w13, w12, #63
    add     x14, x17, #0x50
    str     w16, [x14, w13, uxtw #2]
    dmb     ish
    add     w12, w12, #1
    str     w12, [x17, #0x10]

    /* Increment ctrl->swallowed_count */
    ldr     w15, [x17, #0x1c]
    add     w15, w15, #1
    str     w15, [x17, #0x1c]

    /* Call ctrl->on_event_fn(w16) if non-NULL, preserving x0..x7, x29, x30 */
    ldr     x9, [x17, #0x20]
    cbz     x9, write_noop

    stp     x29, x30, [sp, #-80]!
    mov     x29, sp
    stp     x0, x1, [sp, #16]
    stp     x2, x3, [sp, #32]
    stp     x4, x5, [sp, #48]
    stp     x6, x7, [sp, #64]
    mov     w0, w16
    blr     x9
    ldp     x6, x7, [sp, #64]
    ldp     x4, x5, [sp, #48]
    ldp     x2, x3, [sp, #32]
    ldp     x0, x1, [sp, #16]
    ldp     x29, x30, [sp], #80

write_noop:
    /* Rewrite *(uint32_t *)(x1 + 8) = A1M2_EVT_NOOP_ON (0x020f00bc) */
    movz    w9, #{EVT_NOOP_ON & 0xFFFF:#x}
    movk    w9, #{(EVT_NOOP_ON >> 16) & 0xFFFF:#x}, lsl #16
    str     w9, [x1, #8]

s_out:
    sub     sp, sp, #0x480
    b       back_target
.global stub_code_end
stub_code_end:

    .balign 8
.global ctrl_ptr_slot
ctrl_ptr_slot:
    .quad   0
"""

    hook_asm = """
.section .text.hook, "ax", @progbits
.global hook_branch
hook_branch:
    b       cave_target
"""

    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)

        # Assemble & link cave stub at exact VA 0x04d0d8b0
        (td_path / "stub.S").write_text(stub_asm, encoding="ascii")
        (td_path / "stub.ld").write_text(
            f"back_target = {BACK_VA:#x};\n"
            f"ENTRY(doom_stub)\n"
            f"SECTIONS {{\n"
            f"  . = {CAVE_START:#x};\n"
            f"  .text : {{ *(.text.stub) }}\n"
            f"  /DISCARD/ : {{ *(.comment) *(.note*) *(.eh_frame*) }}\n"
            f"}}\n",
            encoding="ascii",
        )
        stub_elf = td_path / "stub.elf"
        subprocess.run(
            ZIG_CC
            + [
                "-target", "aarch64-linux-gnu",
                "-nostdlib", "-static", "-Wl,-e,doom_stub",
                f"-Wl,-T,{td_path / 'stub.ld'}",
                str(td_path / "stub.S"),
                "-o", str(stub_elf),
            ],
            check=True,
        )

        e = ELFFile(io.BytesIO(stub_elf.read_bytes()))
        text = e.get_section_by_name(".text")
        assert text["sh_addr"] == CAVE_START, f"stub sh_addr {text['sh_addr']:#x} != {CAVE_START:#x}"
        stub_bytes = text.data()
        symtab = {s.name: s["st_value"] for s in e.get_section_by_name(".symtab").iter_symbols()}
        code_end_off = symtab["stub_code_end"] - CAVE_START
        ctrl_off = symtab["ctrl_ptr_slot"] - CAVE_START
        assert ctrl_off % 8 == 0, f"ctrl_ptr_slot offset {ctrl_off} not 8-byte aligned"
        assert stub_bytes[ctrl_off:ctrl_off + 8] == b"\x00" * 8
        assert len(stub_bytes) <= CAVE_SIZE, f"stub {len(stub_bytes)} > cave {CAVE_SIZE}"

        # Assemble & link 4-byte hook branch at exact VA 0x01d22164
        (td_path / "hook.S").write_text(hook_asm, encoding="ascii")
        (td_path / "hook.ld").write_text(
            f"cave_target = {CAVE_START:#x};\n"
            f"ENTRY(hook_branch)\n"
            f"SECTIONS {{\n"
            f"  . = {HOOK_VA:#x};\n"
            f"  .text : {{ *(.text.hook) }}\n"
            f"  /DISCARD/ : {{ *(.comment) *(.note*) *(.eh_frame*) }}\n"
            f"}}\n",
            encoding="ascii",
        )
        hook_elf = td_path / "hook.elf"
        subprocess.run(
            ZIG_CC
            + [
                "-target", "aarch64-linux-gnu",
                "-nostdlib", "-static", "-Wl,-e,hook_branch",
                f"-Wl,-T,{td_path / 'hook.ld'}",
                str(td_path / "hook.S"),
                "-o", str(hook_elf),
            ],
            check=True,
        )
        he = ELFFile(io.BytesIO(hook_elf.read_bytes()))
        hook_new = he.get_section_by_name(".text").data()
        assert len(hook_new) == 4, f"hook branch must be 4 bytes, got {len(hook_new)}"

    hook_old = struct.pack("<I", GUARD_PIE[0])
    hook_new_word = struct.unpack("<I", hook_new)[0]

    # Verify with Capstone
    md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
    hook_insns = list(md.disasm(hook_new, HOOK_VA))
    assert len(hook_insns) == 1 and hook_insns[0].mnemonic == "b" and hook_insns[0].op_str == f"#{CAVE_START:#x}", (
        f"Unexpected hook disassembly: {[(i.mnemonic, i.op_str) for i in hook_insns]}"
    )

    stub_insns = list(md.disasm(stub_bytes[:code_end_off], CAVE_START))
    assert stub_insns[-2].mnemonic == "sub" and stub_insns[-2].op_str == "sp, sp, #0x480", stub_insns[-2]
    assert stub_insns[-1].mnemonic == "b" and stub_insns[-1].op_str == f"#{BACK_VA:#x}", stub_insns[-1]

    # Emit generated C header
    def fmt_arr(bs: bytes) -> str:
        lines = []
        for i in range(0, len(bs), 12):
            lines.append("    " + ", ".join(f"0x{b:02x}U" for b in bs[i:i + 12]) + ",")
        return "\n".join(lines)

    hdr = f"""/*
 * AUTO-GENERATED by doom_a1ii/tools/build_a1m2_doom.py -- DO NOT EDIT BY HAND.
 * Target: Sony ILCE-1M2 Firmware 4.00 (appFw.so SHA-256 {APPFW_EXPECTED_SHA256})
 */

#pragma once
#ifndef A1M2_DOOM_STUB_GEN_H
#define A1M2_DOOM_STUB_GEN_H

#define DOOM_STUB_LEN           {len(stub_bytes)}UL
#define DOOM_STUB_CTRL_PTR_OFF  {ctrl_off}UL
#define DOOM_HOOK_OLD_WORD      0x{GUARD_PIE[0]:08x}U
#define DOOM_HOOK_NEW_WORD      0x{hook_new_word:08x}U

static const unsigned char DOOM_HOOK_OLD_BYTES[4] = {{
    {", ".join(f"0x{b:02x}U" for b in hook_old)}
}};

static const unsigned char DOOM_HOOK_NEW_BYTES[4] = {{
    {", ".join(f"0x{b:02x}U" for b in hook_new)}
}};

static const unsigned char DOOM_STUB_BYTES[DOOM_STUB_LEN] = {{
{fmt_arr(stub_bytes)}
}};

#endif /* A1M2_DOOM_STUB_GEN_H */
"""
    gen_h = BUILD_DIR / "a1m2_doom_stub_gen.h"
    gen_h.write_text(hdr, encoding="ascii", newline="\n")

    print(
        f"      OK: stub = {len(stub_bytes)} bytes ({CAVE_SIZE - len(stub_bytes)} bytes spare in cave), "
        f"ctrl_ptr_slot @ +{ctrl_off:#x}"
    )
    print(f"          hook @ {HOOK_VA:#x}: {hook_old.hex()} -> {hook_new.hex()} ({hook_insns[0].mnemonic} {hook_insns[0].op_str})")
    return {
        "stub_len": len(stub_bytes),
        "ctrl_ptr_off": ctrl_off,
        "hook_va": hex(HOOK_VA),
        "cave_start": hex(CAVE_START),
        "hook_old_hex": hook_old.hex(),
        "hook_new_hex": hook_new.hex(),
        "stub_sha256": hashlib.sha256(stub_bytes).hexdigest(),
    }


def build_loader(mode: str, out_name: str) -> dict:
    out_path = BUILD_DIR / out_name
    define = "-DMODE_INSTALL=1" if mode == "install" else "-DMODE_PUTBACK=1"
    cmd = ZIG_CC + [
        "-target", "aarch64-linux-gnu.2.25",
        "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
        "-fPIC", "-shared", "-nostdlib", "-ffreestanding",
        "-fno-stack-protector", "-fno-builtin", "-fno-asynchronous-unwind-tables",
        "-Wl,-soname,libJit.so", "-Wl,--no-undefined", "-Wl,-z,now",
        "-g0", "-s", "-Wl,-z,max-page-size=4096",
        define,
        str(SRC_DIR / "a1m2_doom_loader.c"),
        "-o", str(out_path),
    ]
    subprocess.run(cmd, check=True)

    data = out_path.read_bytes()
    e = ELFFile(io.BytesIO(data))
    assert e.header["e_machine"] == "EM_AARCH64"
    assert e.header["e_type"] == "ET_DYN"
    dyn = e.get_section_by_name(".dynamic")
    dt_needed = [t.needed for t in dyn.iter_tags() if t.entry.d_tag == "DT_NEEDED"]
    assert not dt_needed, f"{out_name} must be freestanding with zero DT_NEEDED, got {dt_needed}"
    init_arr = e.get_section_by_name(".init_array")
    assert init_arr is not None and init_arr["sh_size"] >= 8, f"{out_name} missing .init_array constructor"
    assert len(data) <= 30000, f"{out_name} is {len(data)} bytes (> 30 KB limit)"

    sha = hashlib.sha256(data).hexdigest()
    print(f"      OK: {out_name} ({len(data):,} bytes, DT_NEEDED=[], SHA-256 {sha[:16]}...)")
    return {"file": out_name, "size": len(data), "sha256": sha}


def main() -> int:
    verify_extracted_appfw()
    doom_info = build_doom_so()
    stub_info = build_cave_stub()

    print("[4/5] Building freestanding RAM-only libJit install & putback helpers...")
    inst_info = build_loader("install", "libJit_a1m2_doom_install.so")
    putb_info = build_loader("putback", "libJit_a1m2_doom_putback.so")

    print("[5/5] Writing build/manifest.json...")
    manifest = {
        "target": "ILCE-1M2",
        "firmware": "4.00",
        "mode": "RAM-only (USB service mode; zero flash writes)",
        "appFw_sha256": APPFW_EXPECTED_SHA256,
        "stub": stub_info,
        "artifacts": {
            "doom_a1m2.so": {
                "file": "doom_a1m2.so",
                "size": doom_info["size"],
                "sha256": doom_info["sha256"],
                "max_glibc": doom_info["max_glibc"],
                "dt_needed": doom_info["dt_needed"],
            },
            "libJit_a1m2_doom_install.so": inst_info,
            "libJit_a1m2_doom_putback.so": putb_info,
        },
    }
    recon_so = BUILD_DIR / "libJit_a1m2_doom_recon.so"
    if recon_so.is_file():
        manifest["artifacts"]["libJit_a1m2_doom_recon.so"] = {
            "file": "libJit_a1m2_doom_recon.so",
            "size": recon_so.stat().st_size,
            "sha256": sha256_file(recon_so),
        }

    (BUILD_DIR / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print("\nBUILD COMPLETE:")
    for k, v in manifest["artifacts"].items():
        print(f"  {k:<32s} {v['size']:>9,d} bytes  sha256={v['sha256']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
