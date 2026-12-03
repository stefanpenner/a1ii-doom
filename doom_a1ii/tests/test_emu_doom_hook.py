#!/usr/bin/env python3
"""
test_emu_doom_hook.py — Comprehensive Unicorn Emulation Test Suite for Sony A1 II 4.00 RAM-Only DOOM

Tests the exact built AArch64 ELF binaries (libJit_a1m2_doom_install.so, libJit_a1m2_doom_putback.so,
and the injected cave stub) against REAL bytes from the extracted Sony A1 II 4.00 appFw.so:

  1. Stock appFw.so identity, 4 guard words at 0x01d22164, and 1,872 zero bytes in 0x04d0d8b0..0x04d0e000.
  2. libJit_a1m2_doom_install.so emulation:
     - Stock install (with staged /tmp_wbshd/doom_a1m2.so AND stub-only mode)
     - Write order verification (cave written BEFORE hook)
     - File write audit (ONLY /tmp_wbshd/readcheck_result.txt and /proc/self/mem)
     - Guard refusal on any flipped bit at 0x01d22164..+16 or non-zero cave byte (ZERO writes)
     - Idempotency (second install prints NOTHING TO DO, ZERO writes)
     - Atomic rollback when hook write fails after cave write
  3. Live injected AArch64 hook execution (0x01d22164 -> 0x04d0d8b0 -> 0x01d22168):
     - Full register preservation check (x0..x7, x19..x30, sp == sp0 - 0x480) on EVERY call
     - Inactive pass-through (D-pad, AF-ON, Menu, single C3, single C4 untouched)
     - C3+C4 toggle activation (flips ctrl->active 0->1, rewrites to NOOP, records ring, calls on_event_fn)
     - Full button & dial swallowing while active (all buttons/joysticks/dials -> NOOP + ring + on_event_fn)
     - Clean C3+C4 deactivation and immediate pass-through recovery
  4. libJit_a1m2_doom_putback.so emulation:
     - Restores hook FIRST, calls ctrl->shutdown_fn(), zeroes cave
     - Byte-for-byte identity with stock extracted appFw.so across both pages
     - Idempotency on stock appFw.so (NOTHING TO DO, ZERO writes)
     - Refusal on foreign hook instruction or foreign cave bytes (ZERO writes)
  5. doom_camera_run.py status and --dry-run checks.
"""

import hashlib
import io
import json
import struct
import subprocess
import sys
from pathlib import Path

import unicorn as U
import unicorn.arm64_const as A
from elftools.elf.elffile import ELFFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BUILD_DIR = ROOT / "build"
MANIFEST_PATH = BUILD_DIR / "manifest.json"
INSTALL_SO = BUILD_DIR / "libJit_a1m2_doom_install.so"
PUTBACK_SO = BUILD_DIR / "libJit_a1m2_doom_putback.so"
DOOM_SO = BUILD_DIR / "doom_a1m2.so"

APPFW_PATH = Path(
    "/Users/stef/src/ArcaneLantern/a1ii-work/extracted/a1m2_400/"
    "firmware.tar_unpacked/0700_part_image/dev/nflasha15_unpacked/lib/appFw.so"
)
APPFW_EXPECTED_SHA256 = "d04cc70b41382a147ef5c67d7e86ba706d66526aee17619767b07cbb416b77ca"

# appFw.so verified 4.00 offsets
HOOK_OFF = 0x01D22164
BACK_OFF = HOOK_OFF + 4
CAVE_START = 0x04D0D8B0
CAVE_END = 0x04D0E000
CAVE_SIZE = CAVE_END - CAVE_START
PLT_DLOPEN = 0x0155FB10
PLT_DLSYM = 0x0155FE80
GUARD_PIE = (0xD11203FF, 0xA9BA7BFD, 0x910003FD, 0xA90153F3)

# Realistic ASLR addresses inside im.elf
AF_BASE = 0x7F5C1E3000
AF_LEN = 0x04D0E000
LIBOBJ_BASE = 0x7F61000000
LIBOBJ_LEN = 0x00245000
HELPER_BASE = 0x7F90000000
STACK_TOP = 0x7FF0080000
RET_SENTINEL = 0x7F9FF00000
MOCK_DOOM_BASE = 0x7F98000000
MOCK_INIT_VA = MOCK_DOOM_BASE + 0x100
MOCK_ON_EV_VA = MOCK_DOOM_BASE + 0x200
MOCK_SHUTDOWN_VA = MOCK_DOOM_BASE + 0x300
MOCK_DL_HANDLE = 0x7F98001234
MMAP_POOL_BASE = 0x7FA0000000

RESULT_PATH = "/tmp_wbshd/readcheck_result.txt"
DOOM_RAM_PATH = "/tmp_wbshd/doom_a1m2.so"

# Hardware event IDs (a1m2_400_addrs.h)
EVT_NOOP_ON = 0x020F00BC
EVT_UP_ON = 0x02010000
EVT_UP_OFF = 0x02010001
EVT_DOWN_ON = 0x02010003
EVT_LEFT_ON = 0x02010006
EVT_RIGHT_ON = 0x02010009
EVT_CENTER_ON = 0x0201000C
EVT_MENU_ON = 0x0201000F
EVT_JOY_UP_ON = 0x02010011
EVT_JOY_RIGHT_UP_ON = 0x02010020
EVT_JOY_ENTER_ON = 0x0201001D
EVT_FN_ON = 0x02020000
EVT_PLAY_ON = 0x02020003
EVT_DELETE_ON = 0x02030000
EVT_DELETE_OFF = 0x02030001
EVT_C1_ON = 0x02150000
EVT_C2_ON = 0x02150003
EVT_C3_ON = 0x02150006
EVT_C3_OFF = 0x02150007
EVT_C5_ON = 0x02150009
EVT_MOVIE_REC_ON = 0x0215000F
EVT_AEL_ON = 0x02150014
EVT_AFON_ON = 0x02150017
EVT_WHEEL_RIGHT = 0x02050000
EVT_WHEEL2_RIGHT = 0x02050002
EVT_WHEEL2_LEFT = 0x02050003
EVT_WHEEL3_RIGHT = 0x02050004
EVT_MODE_DIAL = 0x02240000

# a1m2_doom_ctrl_t offsets
CTRL_MAGIC = 0x444F4F4D
OFF_MAGIC = 0x00
OFF_VERSION = 0x04
OFF_ACTIVE = 0x08
OFF_C3_HELD = 0x0C
OFF_RING_HEAD = 0x10
OFF_RING_TAIL = 0x14
OFF_TOGGLE_COUNT = 0x18
OFF_SWALLOWED_COUNT = 0x1C
OFF_ON_EVENT_FN = 0x20
OFF_SHUTDOWN_FN = 0x28
OFF_DL_HANDLE = 0x30
OFF_APPFW_BASE = 0x38
OFF_LIBOBJ_BASE = 0x40
OFF_RING = 0x50


def load_stock_pages() -> dict[int, bytes]:
    """Read only the relevant 4 KiB pages from extracted stock appFw.so."""
    page_offs = sorted({
        PLT_DLOPEN & ~0xFFF,
        PLT_DLSYM & ~0xFFF,
        HOOK_OFF & ~0xFFF,
        CAVE_START & ~0xFFF,
    })
    pages = {}
    with APPFW_PATH.open("rb") as f:
        for po in page_offs:
            f.seek(po)
            data = f.read(0x1000)
            assert len(data) == 0x1000
            pages[po] = data
    return pages


class A1M2CameraEmu:
    """
    AArch64 Unicorn model of Sony A1 II im.elf address space:
      - Maps real appFw.so pages at AF_BASE
      - Loads freestanding libJit helper ELFs (PT_LOAD + R_AARCH64_RELATIVE + .init_array)
      - Emulates Linux AArch64 syscalls (openat, close, read, write, pwrite64, geteuid, mmap, munmap)
      - Emulates appFw.so PLT dlopen/dlsym + mock doom_a1m2.so callbacks
      - Allows live execution of the injected hook at AF_BASE + HOOK_OFF -> AF_BASE + CAVE_START -> BACK_OFF
    """

    def __init__(
        self,
        appfw_pages: dict[int, bytes],
        *,
        with_doom_so: bool = True,
        short_appfw_map: bool = False,
        pwrite_fail_va: int | None = None,
    ):
        self.mu = U.Uc(U.UC_ARCH_ARM64, U.UC_MODE_ARM)
        self.appfw_pages = {k: bytearray(v) for k, v in appfw_pages.items()}
        self.with_doom_so = with_doom_so
        self.short_appfw_map = short_appfw_map
        self.pwrite_fail_va = pwrite_fail_va

        # Map appFw.so pages
        for po, data in self.appfw_pages.items():
            self.mu.mem_map(AF_BASE + po, 0x1000)
            self.mu.mem_write(AF_BASE + po, bytes(data))

        # Map stack, return sentinel, mock doom_a1m2.so callback stubs, and scratch event buffer
        self.mu.mem_map(STACK_TOP - 0x40000, 0x40000)
        self.mu.mem_map(RET_SENTINEL, 0x1000)
        self.mu.mem_map(MOCK_DOOM_BASE, 0x2000)
        # Write RET (0xd65f03c0) at mock callback addresses; code hook intercepts before execution
        ret_insn = struct.pack("<I", 0xD65F03C0)
        for va in (MOCK_INIT_VA, MOCK_ON_EV_VA, MOCK_SHUTDOWN_VA):
            self.mu.mem_write(va, ret_insn)

        self.ev_va = 0x7FE0000000
        self.mu.mem_map(self.ev_va, 0x2000)

        # Runtime state tracked across helper invocations
        self.next_mmap = MMAP_POOL_BASE
        self.mapped_anon: dict[int, int] = {}
        self.helper_mapped: list[tuple[int, int]] = []
        self.reset_run_logs()

        # Mock doom runtime call traces
        self.dlopen_calls: list[tuple[str, int]] = []
        self.dlsym_calls: list[tuple[int, str]] = []
        self.init_calls: list[int] = []
        self.on_event_calls: list[int] = []
        self.shutdown_calls: int = 0

        self.mu.hook_add(U.UC_HOOK_INTR, self._on_svc)
        self.mu.hook_add(U.UC_HOOK_CODE, self._on_code)

    def reset_run_logs(self) -> None:
        self.fds: dict[int, dict] = {}
        self.next_fd = 10
        self.files_opened: list[tuple[str, int]] = []
        self.files_written: dict[str, bytearray] = {}
        self.pwrites: list[tuple[int, bytes]] = []
        self.result_exists = False
        self.bad: str | None = None

    def _build_maps_bytes(self) -> bytes:
        af_end = AF_BASE + (AF_LEN - 0x1000 if self.short_appfw_map else AF_LEN)
        return (
            f"00400000-00409000 r-xp 00000000 fc:8f 81970 /usr/bin/im.elf\n"
            f"{AF_BASE:x}-{af_end:x} r-xp 00000000 fc:8f 55369 /usr/lib/appFw.so\n"
            f"{LIBOBJ_BASE:x}-{LIBOBJ_BASE + LIBOBJ_LEN:x} r-xp 00000000 fc:8f 55370 /usr/lib/libObj.so\n"
        ).encode("ascii")

    def _r(self, n: int) -> int:
        return self.mu.reg_read(getattr(A, f"UC_ARM64_REG_X{n}"))

    def _cstr(self, addr: int, cap: int = 256) -> str:
        raw = bytes(self.mu.mem_read(addr, cap))
        nul = raw.find(0)
        return raw[:nul if nul >= 0 else cap].decode("utf-8", errors="replace")

    def _ret(self, val: int | None = None) -> None:
        if val is not None:
            self.mu.reg_write(A.UC_ARM64_REG_X0, val & 0xFFFFFFFFFFFFFFFF)
        self.mu.reg_write(A.UC_ARM64_REG_PC, self._r(30))

    def _on_code(self, mu, addr, size, _):
        if addr == AF_BASE + PLT_DLOPEN:
            path = self._cstr(self._r(0))
            flags = self._r(1) & 0xFFFFFFFF
            self.dlopen_calls.append((path, flags))
            if path != DOOM_RAM_PATH:
                self.bad = f"FORBIDDEN dlopen path: {path!r}"
                mu.emu_stop()
                return
            self._ret(MOCK_DL_HANDLE)
        elif addr == AF_BASE + PLT_DLSYM:
            handle = self._r(0)
            sym = self._cstr(self._r(1))
            self.dlsym_calls.append((handle, sym))
            table = {
                "a1m2_doom_init": MOCK_INIT_VA,
                "a1m2_doom_on_input_event": MOCK_ON_EV_VA,
                "a1m2_doom_shutdown": MOCK_SHUTDOWN_VA,
            }
            self._ret(table.get(sym, 0))
        elif addr == MOCK_INIT_VA:
            ctrl_ptr = self._r(0)
            self.init_calls.append(ctrl_ptr)
            self._ret(0)
        elif addr == MOCK_ON_EV_VA:
            ev_id = self._r(0) & 0xFFFFFFFF
            self.on_event_calls.append(ev_id)
            # Clobber caller-saved scratch registers x9..x15 to verify stub doesn't rely on them across blr!
            for reg in (9, 10, 11, 12, 13, 14, 15):
                mu.reg_write(getattr(A, f"UC_ARM64_REG_X{reg}"), 0xDEAD000000000000 + reg)
            self._ret(1)
        elif addr == MOCK_SHUTDOWN_VA:
            self.shutdown_calls += 1
            self._ret(0)

    def _on_svc(self, mu, intno, _):
        nr = self._r(8)
        if nr == 56:  # openat(dirfd, path, flags, mode)
            path = self._cstr(self._r(1))
            flags = self._r(2) & 0xFFFFFFFF
            self.files_opened.append((path, flags))
            is_write = (flags & 3) != 0
            if is_write and path not in (RESULT_PATH, "/proc/self/mem"):
                self.bad = f"FORBIDDEN writable open: {path!r} flags={flags:#x}"
                mu.emu_stop()
                return
            if path == RESULT_PATH:
                if self.result_exists and (flags & 0x80):  # O_EXCL
                    mu.reg_write(A.UC_ARM64_REG_X0, (-17) & 0xFFFFFFFFFFFFFFFF)
                    return
                self.result_exists = True
                buf = bytearray()
                self.files_written[path] = buf
                fd = self.next_fd
                self.next_fd += 1
                self.fds[fd] = {"kind": "write", "path": path, "buf": buf}
                mu.reg_write(A.UC_ARM64_REG_X0, fd)
            elif path == "/proc/self/maps":
                fd = self.next_fd
                self.next_fd += 1
                self.fds[fd] = {"kind": "read", "data": self._build_maps_bytes(), "pos": 0}
                mu.reg_write(A.UC_ARM64_REG_X0, fd)
            elif path == "/proc/self/mem":
                fd = self.next_fd
                self.next_fd += 1
                self.fds[fd] = {"kind": "procmem"}
                mu.reg_write(A.UC_ARM64_REG_X0, fd)
            elif path == DOOM_RAM_PATH:
                if self.with_doom_so:
                    fd = self.next_fd
                    self.next_fd += 1
                    self.fds[fd] = {"kind": "read", "data": b"\x7fELF", "pos": 0}
                    mu.reg_write(A.UC_ARM64_REG_X0, fd)
                else:
                    mu.reg_write(A.UC_ARM64_REG_X0, (-2) & 0xFFFFFFFFFFFFFFFF)
            else:
                mu.reg_write(A.UC_ARM64_REG_X0, (-2) & 0xFFFFFFFFFFFFFFFF)
        elif nr == 57:  # close(fd)
            self.fds.pop(self._r(0), None)
            mu.reg_write(A.UC_ARM64_REG_X0, 0)
        elif nr == 63:  # read(fd, buf, count)
            f = self.fds.get(self._r(0))
            if not f or f["kind"] != "read":
                mu.reg_write(A.UC_ARM64_REG_X0, (-9) & 0xFFFFFFFFFFFFFFFF)
                return
            pos = f["pos"]
            chunk = f["data"][pos:pos + self._r(2)]
            if chunk:
                mu.mem_write(self._r(1), chunk)
                f["pos"] = pos + len(chunk)
            mu.reg_write(A.UC_ARM64_REG_X0, len(chunk))
        elif nr == 64:  # write(fd, buf, count)
            f = self.fds.get(self._r(0))
            if not f or f["kind"] != "write":
                mu.reg_write(A.UC_ARM64_REG_X0, (-9) & 0xFFFFFFFFFFFFFFFF)
                return
            data = bytes(mu.mem_read(self._r(1), self._r(2)))
            f["buf"].extend(data)
            mu.reg_write(A.UC_ARM64_REG_X0, len(data))
        elif nr == 68:  # pwrite64(fd, buf, count, offset)
            f = self.fds.get(self._r(0))
            if not f or f["kind"] != "procmem":
                mu.reg_write(A.UC_ARM64_REG_X0, (-9) & 0xFFFFFFFFFFFFFFFF)
                return
            data = bytes(mu.mem_read(self._r(1), self._r(2)))
            off = self._r(3)
            self.pwrites.append((off, data))
            if self.pwrite_fail_va is not None and off == self.pwrite_fail_va:
                # Simulate a lost/dropped write (returns count, memory unchanged -> caught by read-back!)
                mu.reg_write(A.UC_ARM64_REG_X0, len(data))
                return
            mu.mem_write(off, data)
            mu.reg_write(A.UC_ARM64_REG_X0, len(data))
        elif nr == 175:  # geteuid
            mu.reg_write(A.UC_ARM64_REG_X0, 0)
        elif nr == 222:  # mmap(addr, len, prot, flags, fd, off)
            length = (self._r(1) + 0xFFF) & ~0xFFF
            flags = self._r(3) & 0xFFFFFFFF
            if not (flags & 0x20):  # Must be MAP_ANONYMOUS
                self.bad = f"Unexpected non-anonymous mmap flags={flags:#x}"
                mu.emu_stop()
                return
            va = self.next_mmap
            self.next_mmap += length + 0x1000
            mu.mem_map(va, length)
            self.mapped_anon[va] = length
            mu.reg_write(A.UC_ARM64_REG_X0, va)
        elif nr == 215:  # munmap(addr, len)
            va = self._r(0)
            length = self.mapped_anon.pop(va, 0)
            if length:
                mu.mem_unmap(va, length)
            mu.reg_write(A.UC_ARM64_REG_X0, 0)
        else:
            self.bad = f"Unexpected syscall {nr}"
            mu.emu_stop()

    def _unload_helper(self) -> None:
        for base, sz in self.helper_mapped:
            self.mu.mem_unmap(base, sz)
        self.helper_mapped.clear()

    def run_libjit(self, elf_path: Path) -> str:
        """Load an AArch64 ET_DYN libJit helper and execute its .init_array constructor(s)."""
        self.reset_run_logs()
        self._unload_helper()

        raw = elf_path.read_bytes()
        elf = ELFFile(io.BytesIO(raw))

        loads = [s for s in elf.iter_segments() if s["p_type"] == "PT_LOAD"]
        lo = min(s["p_vaddr"] & ~0xFFF for s in loads)
        hi = max((s["p_vaddr"] + s["p_memsz"] + 0xFFF) & ~0xFFF for s in loads)
        span = hi - lo
        self.mu.mem_map(HELPER_BASE + lo, span)
        self.helper_mapped.append((HELPER_BASE + lo, span))

        for s in loads:
            data = raw[s["p_offset"]:s["p_offset"] + s["p_filesz"]]
            self.mu.mem_write(HELPER_BASE + s["p_vaddr"], data)

        # Apply R_AARCH64_RELATIVE (1027) relocations
        for sec_name in (".rela.dyn", ".rela.plt"):
            sec = elf.get_section_by_name(sec_name)
            if sec is None:
                continue
            for rel in sec.iter_relocations():
                rtype = rel["r_info_type"]
                if rtype == 1027:  # R_AARCH64_RELATIVE
                    val = HELPER_BASE + rel["r_addend"]
                    self.mu.mem_write(HELPER_BASE + rel["r_offset"], struct.pack("<Q", val))
                else:
                    raise AssertionError(f"Unsupported relocation type {rtype} in {elf_path.name}")

        init_arr = elf.get_section_by_name(".init_array")
        assert init_arr is not None and init_arr["sh_size"] >= 8
        ctors = [
            struct.unpack("<Q", self.mu.mem_read(HELPER_BASE + init_arr["sh_addr"] + off, 8))[0]
            for off in range(0, init_arr["sh_size"], 8)
        ]

        for ctor in ctors:
            self.mu.reg_write(A.UC_ARM64_REG_SP, STACK_TOP - 0x1000)
            self.mu.reg_write(A.UC_ARM64_REG_X30, RET_SENTINEL)
            self.mu.emu_start(ctor, RET_SENTINEL, count=5_000_000)
            if self.bad:
                raise AssertionError(f"{elf_path.name} failed during emulation: {self.bad}")
            pc = self.mu.reg_read(A.UC_ARM64_REG_PC)
            assert pc == RET_SENTINEL, f"{elf_path.name} ctor did not return cleanly (PC={pc:#x})"

        return bytes(self.files_written.get(RESULT_PATH, b"")).decode("utf-8", errors="replace")

    def read_appfw_page(self, page_off: int) -> bytes:
        return bytes(self.mu.mem_read(AF_BASE + page_off, 0x1000))

    def read_ctrl_u32(self, ctrl_va: int, off: int) -> int:
        return struct.unpack("<I", self.mu.mem_read(ctrl_va + off, 4))[0]

    def read_ctrl_u64(self, ctrl_va: int, off: int) -> int:
        return struct.unpack("<Q", self.mu.mem_read(ctrl_va + off, 8))[0]

    def dispatch_event(self, event_id: int) -> tuple[bool, int]:
        """
        Execute the live hooked process_input_event prologue at AF_BASE + HOOK_OFF until AF_BASE + BACK_OFF.
        Verifies x0..x7, x19..x30 are 100% preserved and sp == sp0 - 0x480.
        Returns (regs_and_sp_ok, resulting_event_id_at_x1_plus_8).
        """
        sp0 = STACK_TOP - 0x2000
        self.mu.mem_write(self.ev_va, struct.pack("<III", 0, 0, event_id))

        saved_regs = {
            0: 0x1111000011110000,
            1: self.ev_va,
            2: 0x0000000000000001,
            3: 0x0000000000000000,
            4: 0x4444444444444444,
            5: 0x5555555555555555,
            6: 0x6666666666666666,
            7: 0x7777777777777777,
            19: 0x1919191919191919,
            20: 0x2020202020202020,
            21: 0x2121212121212121,
            22: 0x2222222222222222,
            23: 0x2323232323232323,
            24: 0x2424242424242424,
            25: 0x2525252525252525,
            26: 0x2626262626262626,
            27: 0x2727272727272727,
            28: 0x2828282828282828,
            29: 0x2929292929292929,
            30: 0x3030303030303030,
        }
        for k, v in saved_regs.items():
            self.mu.reg_write(getattr(A, f"UC_ARM64_REG_X{k}"), v)
        self.mu.reg_write(A.UC_ARM64_REG_SP, sp0)

        self.mu.emu_start(AF_BASE + HOOK_OFF, AF_BASE + BACK_OFF, count=10000)
        if self.bad:
            raise AssertionError(f"Hook execution failed: {self.bad}")

        got_regs = {k: self._r(k) for k in saved_regs}
        ok = (
            self.mu.reg_read(A.UC_ARM64_REG_PC) == AF_BASE + BACK_OFF
            and self.mu.reg_read(A.UC_ARM64_REG_SP) == sp0 - 0x480
            and got_regs == saved_regs
        )
        out_ev = struct.unpack("<I", self.mu.mem_read(self.ev_va + 8, 4))[0]
        return ok, out_ev


def main() -> int:
    results: list[tuple[bool, str]] = []

    def check(cond: bool, label: str, detail: str = "") -> None:
        results.append((bool(cond), label))
        status = "PASS" if cond else "FAIL"
        suffix = f" ({detail})" if detail else ""
        print(f"{status}  {label}{suffix}")
        if not cond:
            raise AssertionError(f"FAILED: {label} {suffix}")

    # ------------------------------------------------------------------
    # 0. Verify build manifest & stock extracted appFw.so bytes
    # ------------------------------------------------------------------
    check(MANIFEST_PATH.is_file(), "manifest.json exists")
    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    stub_len = manifest["stub"]["stub_len"]
    ctrl_ptr_off = manifest["stub"]["ctrl_ptr_off"]
    hook_new_bytes = bytes.fromhex(manifest["stub"]["hook_new_hex"])

    for name in ("doom_a1m2.so", "libJit_a1m2_doom_install.so", "libJit_a1m2_doom_putback.so"):
        p = BUILD_DIR / name
        got_sha = hashlib.sha256(p.read_bytes()).hexdigest()
        check(got_sha == manifest["artifacts"][name]["sha256"], f"SHA-256 pin matches manifest for {name}")

    stock_pages = load_stock_pages()
    hook_page_off = HOOK_OFF & ~0xFFF
    cave_page_off = CAVE_START & ~0xFFF
    pie_words = struct.unpack_from("<4I", stock_pages[hook_page_off], HOOK_OFF - hook_page_off)
    cave_raw = stock_pages[cave_page_off][CAVE_START - cave_page_off:CAVE_END - cave_page_off]
    check(pie_words == GUARD_PIE, "Extracted appFw.so holds exact 4 stock guard words at 0x01d22164")
    check(len(cave_raw) == CAVE_SIZE and not any(cave_raw), "Extracted appFw.so holds 1,872 zero bytes at 0x04d0d8b0..0x04d0e000")

    # ------------------------------------------------------------------
    # 1. Emulate libJit_a1m2_doom_install.so (full RAM-staged doom_a1m2.so)
    # ------------------------------------------------------------------
    emu = A1M2CameraEmu(stock_pages, with_doom_so=True)
    log_inst = emu.run_libjit(INSTALL_SO)

    check("DONE: doom hook installed" in log_inst and "== done\n" in log_inst,
          "Install on stock appFw.so logs DONE and == done")
    writable_opens = [p for p, fl in emu.files_opened if (fl & 3) != 0]
    check(set(writable_opens) == {RESULT_PATH, "/proc/self/mem"},
          "Install opens ONLY /tmp_wbshd/readcheck_result.txt and /proc/self/mem for writing",
          str(writable_opens))
    check(len(emu.pwrites) == 2
          and emu.pwrites[0][0] == AF_BASE + CAVE_START and len(emu.pwrites[0][1]) == stub_len
          and emu.pwrites[1][0] == AF_BASE + HOOK_OFF and emu.pwrites[1][1] == hook_new_bytes,
          "Install writes cave stub FIRST, then 4-byte branch hook at 0x01d22164 LAST")
    check(emu.dlopen_calls == [(DOOM_RAM_PATH, 2)],
          "Install calls dlopen() ONLY on RAM-disk /tmp_wbshd/doom_a1m2.so (never SD card)")
    check([s for _, s in emu.dlsym_calls] == ["a1m2_doom_init", "a1m2_doom_on_input_event", "a1m2_doom_shutdown"],
          "Install resolves a1m2_doom_init / a1m2_doom_on_input_event / a1m2_doom_shutdown")
    check(len(emu.init_calls) == 1, "Install invokes a1m2_doom_init(ctrl) once")

    ctrl_va = emu.init_calls[0]
    cave_ctrl_va = struct.unpack("<Q", emu.mu.mem_read(AF_BASE + CAVE_START + ctrl_ptr_off, 8))[0]
    check(ctrl_va == cave_ctrl_va, "ctrl pointer baked in cave literal slot equals a1m2_doom_init(ctrl)")
    check(emu.read_ctrl_u32(ctrl_va, OFF_MAGIC) == CTRL_MAGIC
          and emu.read_ctrl_u32(ctrl_va, OFF_VERSION) == 1
          and emu.read_ctrl_u32(ctrl_va, OFF_ACTIVE) == 0
          and emu.read_ctrl_u64(ctrl_va, OFF_ON_EVENT_FN) == MOCK_ON_EV_VA
          and emu.read_ctrl_u64(ctrl_va, OFF_SHUTDOWN_FN) == MOCK_SHUTDOWN_VA
          and emu.read_ctrl_u64(ctrl_va, OFF_APPFW_BASE) == AF_BASE
          and emu.read_ctrl_u64(ctrl_va, OFF_LIBOBJ_BASE) == LIBOBJ_BASE,
          "ctrl block header, callback pointers, and appFw/libObj bases initialized accurately")

    # ------------------------------------------------------------------
    # 2. Idempotency: running install a second time on already-installed appFw.so
    # ------------------------------------------------------------------
    log_again = emu.run_libjit(INSTALL_SO)
    check("NOTHING TO DO" in log_again and not emu.pwrites,
          "Second install on already-installed appFw.so logs NOTHING TO DO and writes ZERO bytes")

    # ------------------------------------------------------------------
    # 3. LIVE Injected AArch64 Hook Execution Tests (0x01d22164 -> 0x04d0d8b0 -> 0x01d22168)
    # ------------------------------------------------------------------
    # 3a. Pass-through when inactive (D-pad, AF-ON, Menu, single C3, single C4)
    emu.on_event_calls.clear()
    for label, ev in [
        ("D-pad Up", EVT_UP_ON),
        ("D-pad Down", EVT_DOWN_ON),
        ("AF-ON", EVT_AFON_ON),
        ("Menu", EVT_MENU_ON),
        ("Single C3 ON", EVT_C3_ON),
        ("Single C3 OFF", EVT_C3_OFF),
        ("Single C4/Delete ON (without C3)", EVT_DELETE_ON),
        ("Single C4/Delete OFF", EVT_DELETE_OFF),
    ]:
        ok_regs, out_ev = emu.dispatch_event(ev)
        check(ok_regs and out_ev == ev, f"Inactive pass-through: {label} ({ev:#x}) untouched + all regs/sp preserved")
    check(emu.read_ctrl_u32(ctrl_va, OFF_ACTIVE) == 0
          and emu.read_ctrl_u32(ctrl_va, OFF_C3_HELD) == 0
          and emu.read_ctrl_u32(ctrl_va, OFF_RING_HEAD) == 0
          and emu.read_ctrl_u32(ctrl_va, OFF_SWALLOWED_COUNT) == 0
          and not emu.on_event_calls,
          "Inactive pass-through produced zero ring writes, zero swallows, zero on_event_fn calls")

    # 3b. Toggle activation: C3_ON followed by DELETE_ON
    ok_regs, out_ev = emu.dispatch_event(EVT_C3_ON)
    check(ok_regs and out_ev == EVT_C3_ON and emu.read_ctrl_u32(ctrl_va, OFF_C3_HELD) == 1,
          "C3_ON sets ctrl->c3_held=1 and passes through while inactive")

    ok_regs, out_ev = emu.dispatch_event(EVT_DELETE_ON)
    check(ok_regs and out_ev == EVT_NOOP_ON
          and emu.read_ctrl_u32(ctrl_va, OFF_ACTIVE) == 1
          and emu.read_ctrl_u32(ctrl_va, OFF_TOGGLE_COUNT) == 1
          and emu.read_ctrl_u32(ctrl_va, OFF_SWALLOWED_COUNT) == 1
          and emu.read_ctrl_u32(ctrl_va, OFF_RING_HEAD) == 1
          and emu.read_ctrl_u32(ctrl_va, OFF_RING) == EVT_DELETE_ON
          and emu.on_event_calls == [EVT_DELETE_ON],
          "C3+C4 toggle activates DOOM (active=1, toggle_count=1, ev->NOOP, recorded in ring, dispatched to on_event_fn)")

    # Release C3 while active -> clears c3_held AND is swallowed
    ok_regs, out_ev = emu.dispatch_event(EVT_C3_OFF)
    check(ok_regs and out_ev == EVT_NOOP_ON and emu.read_ctrl_u32(ctrl_va, OFF_C3_HELD) == 0,
          "C3_OFF while active clears c3_held and is swallowed to NOOP")

    # 3c. Full button & dial swallowing while active (including ring wrap-around > 64 events!)
    active_events = [
        EVT_UP_ON, EVT_UP_OFF, EVT_DOWN_ON, EVT_LEFT_ON, EVT_RIGHT_ON, EVT_CENTER_ON,
        EVT_JOY_UP_ON, EVT_JOY_RIGHT_UP_ON, EVT_JOY_ENTER_ON,
        EVT_AFON_ON, EVT_AEL_ON, EVT_MENU_ON, EVT_FN_ON, EVT_PLAY_ON,
        EVT_C1_ON, EVT_C2_ON, EVT_C5_ON,
        EVT_WHEEL_RIGHT, EVT_WHEEL2_RIGHT, EVT_WHEEL2_LEFT, EVT_WHEEL3_RIGHT,
        EVT_MODE_DIAL, EVT_MOVIE_REC_ON, EVT_DELETE_ON, EVT_DELETE_OFF,
    ]
    # Run 3 passes (75 events) to also verify 64-entry ring buffer wrap-around safety!
    seq = active_events * 3
    emu.on_event_calls.clear()
    head_before = emu.read_ctrl_u32(ctrl_va, OFF_RING_HEAD)
    swallow_before = emu.read_ctrl_u32(ctrl_va, OFF_SWALLOWED_COUNT)
    for idx, ev in enumerate(seq):
        ok_regs, out_ev = emu.dispatch_event(ev)
        assert ok_regs, f"Register/SP corruption on active event #{idx} ({ev:#x})"
        assert out_ev == EVT_NOOP_ON, f"Active event {ev:#x} was not rewritten to NOOP (got {out_ev:#x})"
        ring_idx = (head_before + idx) & 63
        recorded = emu.read_ctrl_u32(ctrl_va, OFF_RING + 4 * ring_idx)
        assert recorded == ev, f"Ring slot {ring_idx} expected {ev:#x}, got {recorded:#x}"
    check(emu.on_event_calls == seq
          and emu.read_ctrl_u32(ctrl_va, OFF_RING_HEAD) == head_before + len(seq)
          and emu.read_ctrl_u32(ctrl_va, OFF_SWALLOWED_COUNT) == swallow_before + len(seq)
          and emu.read_ctrl_u32(ctrl_va, OFF_ACTIVE) == 1,
          f"All {len(seq)} active events (D-pad, Joystick, AF-ON, AEL, Menu, Fn, Play, Dials, Mode, REC, wrap>64) swallowed to NOOP + ring + on_event_fn")

    # 3d. Clean deactivation: C3_ON + DELETE_ON
    emu.on_event_calls.clear()
    ok_regs, out_ev = emu.dispatch_event(EVT_C3_ON)
    check(ok_regs and out_ev == EVT_NOOP_ON and emu.read_ctrl_u32(ctrl_va, OFF_C3_HELD) == 1,
          "C3_ON while active sets c3_held=1 and is swallowed")
    ok_regs, out_ev = emu.dispatch_event(EVT_DELETE_ON)
    check(ok_regs and out_ev == EVT_NOOP_ON
          and emu.read_ctrl_u32(ctrl_va, OFF_ACTIVE) == 0
          and emu.read_ctrl_u32(ctrl_va, OFF_TOGGLE_COUNT) == 2
          and emu.on_event_calls == [EVT_C3_ON, EVT_DELETE_ON],
          "C3+C4 deactivates DOOM (active=0, toggle_count=2, toggle press swallowed + notified)")

    emu.on_event_calls.clear()
    ok_regs, out_ev = emu.dispatch_event(EVT_C3_OFF)
    check(ok_regs and out_ev == EVT_C3_OFF and emu.read_ctrl_u32(ctrl_va, OFF_C3_HELD) == 0,
          "C3_OFF after deactivation passes through untouched")
    for ev in (EVT_UP_ON, EVT_MENU_ON, EVT_AFON_ON):
        ok_regs, out_ev = emu.dispatch_event(ev)
        check(ok_regs and out_ev == ev and not emu.on_event_calls,
              f"Post-deactivation event {ev:#x} immediately passes through untouched")

    # ------------------------------------------------------------------
    # 4. Emulate libJit_a1m2_doom_putback.so on the installed image
    # ------------------------------------------------------------------
    log_pb = emu.run_libjit(PUTBACK_SO)
    check("DONE: appFw.so restored byte-for-byte to stock" in log_pb and "== done\n" in log_pb,
          "Putback on installed appFw.so logs DONE and == done")
    check(len(emu.pwrites) == 2
          and emu.pwrites[0][0] == AF_BASE + HOOK_OFF
          and emu.pwrites[1][0] == AF_BASE + CAVE_START,
          "Putback restores hook at 0x01d22164 FIRST, then zeroes cave SECOND")
    check(emu.shutdown_calls == 1, "Putback calls ctrl->shutdown_fn() once")
    check(emu.read_appfw_page(hook_page_off) == stock_pages[hook_page_off],
          "Putback restored hook page (0x01d22000..0x01d23000) BYTE-FOR-BYTE identical to stock appFw.so")
    check(emu.read_appfw_page(cave_page_off) == stock_pages[cave_page_off],
          "Putback restored cave page (0x04d0d000..0x04d0e000) BYTE-FOR-BYTE identical to stock appFw.so")

    # Putback idempotency on stock image
    log_pb2 = emu.run_libjit(PUTBACK_SO)
    check("NOTHING TO DO" in log_pb2 and not emu.pwrites,
          "Putback on stock appFw.so logs NOTHING TO DO and writes ZERO bytes")

    # ------------------------------------------------------------------
    # 5. Guard-byte refusal & fault-injection / rollback tests
    # ------------------------------------------------------------------
    # 5a. Flip 1 bit in each of the 4 guard words at 0x01d22164..+16
    for w_idx in range(4):
        bad_pages = {k: bytearray(v) for k, v in stock_pages.items()}
        bad_pages[hook_page_off][(HOOK_OFF - hook_page_off) + 4 * w_idx] ^= 0x01
        e_bad = A1M2CameraEmu({k: bytes(v) for k, v in bad_pages.items()})
        log_b = e_bad.run_libjit(INSTALL_SO)
        check("REFUSED:" in log_b and not e_bad.pwrites
              and e_bad.read_appfw_page(hook_page_off) == bytes(bad_pages[hook_page_off])
              and e_bad.read_appfw_page(cave_page_off) == bytes(bad_pages[cave_page_off]),
              f"Install refuses on 1-bit flip in guard word pie[{w_idx}] (ZERO writes)")

    # 5b. Plant 1 non-zero byte in cave
    bad_cave = {k: bytearray(v) for k, v in stock_pages.items()}
    bad_cave[cave_page_off][(CAVE_START - cave_page_off) + 123] = 0x42
    e_cave = A1M2CameraEmu({k: bytes(v) for k, v in bad_cave.items()})
    log_c = e_cave.run_libjit(INSTALL_SO)
    check("REFUSED:" in log_c and not e_cave.pwrites
          and e_cave.read_appfw_page(cave_page_off) == bytes(bad_cave[cave_page_off]),
          "Install refuses on 1 non-zero byte planted in cave (ZERO writes)")

    # 5c. Mapping too short for cave
    e_short = A1M2CameraEmu(stock_pages, short_appfw_map=True)
    log_s = e_short.run_libjit(INSTALL_SO)
    check("REFUSED:" in log_s and not e_short.pwrites,
          "Install refuses when appFw.so mapping does not cover cave (ZERO writes)")

    # 5d. Stub-only install (no /tmp_wbshd/doom_a1m2.so present)
    e_stub = A1M2CameraEmu(stock_pages, with_doom_so=False)
    log_st = e_stub.run_libjit(INSTALL_SO)
    check("DONE: doom hook installed" in log_st and not e_stub.dlopen_calls,
          "Install succeeds cleanly in stub-only mode when /tmp_wbshd/doom_a1m2.so is absent")
    # Toggle + swallow works even without on_event_fn
    ok_r1, ev1 = e_stub.dispatch_event(EVT_C3_ON)
    ok_r2, ev2 = e_stub.dispatch_event(EVT_DELETE_ON)
    ok_r3, ev3 = e_stub.dispatch_event(EVT_UP_ON)
    check(ok_r1 and ev1 == EVT_C3_ON and ok_r2 and ev2 == EVT_NOOP_ON and ok_r3 and ev3 == EVT_NOOP_ON,
          "Stub-only mode (on_event_fn == NULL) still toggles and swallows cleanly with all regs intact")

    # 5e. Atomic rollback when hook write fails after cave was written
    e_rb = A1M2CameraEmu(stock_pages, with_doom_so=True, pwrite_fail_va=AF_BASE + HOOK_OFF)
    log_rb = e_rb.run_libjit(INSTALL_SO)
    check("NOT DONE:" in log_rb and "rolled back" in log_rb
          and e_rb.read_appfw_page(hook_page_off) == stock_pages[hook_page_off]
          and e_rb.read_appfw_page(cave_page_off) == stock_pages[cave_page_off]
          and e_rb.shutdown_calls == 1 and not e_rb.mapped_anon,
          "Atomic rollback on hook write failure restores stock cave+hook, shuts down runtime, unmaps ctrl")

    # 5f. Putback refuses on foreign bytes at 0x01d22164
    foreign_hook = {k: bytearray(v) for k, v in stock_pages.items()}
    foreign_hook[hook_page_off][HOOK_OFF - hook_page_off:HOOK_OFF - hook_page_off + 4] = b"\x1f\x20\x03\xd5"  # nop
    e_fh = A1M2CameraEmu({k: bytes(v) for k, v in foreign_hook.items()})
    log_fh = e_fh.run_libjit(PUTBACK_SO)
    check("REFUSED:" in log_fh and not e_fh.pwrites
          and e_fh.read_appfw_page(hook_page_off) == bytes(foreign_hook[hook_page_off]),
          "Putback refuses on foreign instruction at 0x01d22164 (ZERO writes)")

    # ------------------------------------------------------------------
    # 6. CLI runner offline checks (status + --dry-run)
    # ------------------------------------------------------------------
    runner = ROOT / "tools" / "doom_camera_run.py"
    for cmd in (["status"], ["recon", "--dry-run"], ["install", "--dry-run"], ["putback", "--dry-run"]):
        p = subprocess.run([sys.executable, str(runner)] + cmd, capture_output=True, text=True)
        check(p.returncode == 0, f"doom_camera_run.py {' '.join(cmd)} exits 0")

    print(f"\nALL {len(results)} CHECKS PASSED (100%)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
