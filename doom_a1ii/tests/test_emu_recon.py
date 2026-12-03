#!/usr/bin/env python3
"""Unicorn AArch64 emulation test suite for the strictly READ-ONLY doom_recon helper.

Verifies `doom_a1ii/build/libJit_a1m2_doom_recon.so` against real pages from the extracted
Sony A1 II (ILCE-1M2) firmware 4.00 `appFw.so` and `libObj.so`:
  1. Stock 4.00 camera with Freedoom WAD on A:/DOOM/FREEDOOM1.WAD -> VERDICT DOOM_RECON_READY,
     OSD_INFO 640x480 fmt=2, WAD_FOUND A:/DOOM/FREEDOOM1.WAD, writes ONLY /tmp_wbshd/readcheck_result.txt.
  2. Existing result file -> does NOTHING (0 writes, 0 dlsym calls).
  3. Foreign appFw.so (1-bit guard mismatch at process_input_event) -> refuses dlsym probe,
     VERDICT DOOM_RECON_NOT_READY.
  4. Dirty cave (1 non-zero byte in [0x04d0d8b0, 0x04d0e000)) -> reports DIRTY,
     VERDICT DOOM_RECON_NOT_READY.
"""

import io
import os
import struct
import sys
from pathlib import Path

from elftools.elf.elffile import ELFFile
import unicorn as U
import unicorn.arm64_const as A

ROOT = Path(__file__).resolve().parents[1]
RECON_SO = ROOT / "build" / "libJit_a1m2_doom_recon.so"
FW_LIB_DIR = Path(
    "/Users/stef/src/ArcaneLantern/a1ii-work/extracted/a1m2_400/"
    "firmware.tar_unpacked/0700_part_image/dev/nflasha15_unpacked/lib"
)
APPFW_PATH = FW_LIB_DIR / "appFw.so"
LIBOBJ_PATH = FW_LIB_DIR / "libObj.so"

RESULT_PATH = "/tmp_wbshd/readcheck_result.txt"

LOAD_BASE   = 0x40000000
STACK_BASE  = 0x50000000
STACK_SIZE  = 0x00100000
RET_SENTINEL = 0x5FFF0000

APPFW_BASE  = 0x7000000000
LIBOBJ_BASE = 0x7100000000
STUB_BASE   = 0x7200000000

APPFW_PLT_DLSYM = 0x0155FE80
APPFW_PIE       = 0x01D22164
APPFW_UI_DRAW   = 0x01683430
APPFW_SYSMODE   = 0x0268EB3C
APPFW_CAVE_START = 0x04D0D8B0
APPFW_CAVE_END   = 0x04D0E000

LIBOBJ_ON_BMP   = 0x000F5314
LIBOBJ_OFF_BMP  = 0x000F52E8
LIBOBJ_PREP_RND = 0x000F5174
LIBOBJ_PREP_SWP = 0x000F5208
LIBOBJ_SWAP     = 0x000F5230

MOCK_BMP_PTR    = 0x7300100000
MOCK_FSYS_H     = 0x7300200000


def pack_dirents(names):
    out = bytearray()
    for idx, name in enumerate(names, 1):
        nb = name.encode("ascii") + b"\x00"
        reclen = (19 + len(nb) + 7) & ~7
        entry = struct.pack("<QqHB", idx, idx * 32, reclen, 8) + nb
        out += entry.ljust(reclen, b"\x00")
    return bytes(out)


def load_elf_so(mu, blob, base):
    ef = ELFFile(io.BytesIO(blob))
    segs = [s for s in ef.iter_segments() if s["p_type"] == "PT_LOAD"]
    lo = min(s["p_vaddr"] for s in segs) & ~0xFFF
    hi = max(s["p_vaddr"] + s["p_memsz"] for s in segs)
    hi = (hi + 0xFFF) & ~0xFFF
    mu.mem_map(base + lo, hi - lo)
    for s in segs:
        mu.mem_write(base + s["p_vaddr"], s.data())

    # Apply R_AARCH64_RELATIVE relocations (.rela.dyn)
    rela = ef.get_section_by_name(".rela.dyn")
    if rela:
        for r in rela.iter_relocations():
            if r["r_info_type"] == 1027:  # R_AARCH64_RELATIVE
                mu.mem_write(base + r["r_offset"], struct.pack("<Q", (base + r["r_addend"]) & 0xFFFFFFFFFFFFFFFF))

    init_arr = ef.get_section_by_name(".init_array")
    assert init_arr is not None and init_arr["sh_size"] >= 8
    ctor = struct.unpack("<Q", mu.mem_read(base + init_arr["sh_addr"], 8))[0]
    return ctor


def map_file_pages(mu, path, base, offsets, patch_cb=None):
    size = path.stat().st_size
    pages = sorted({off & ~0xFFF for off in offsets})
    with path.open("rb") as f:
        for pg in pages:
            f.seek(pg)
            data = bytearray(f.read(0x1000).ljust(0x1000, b"\x00"))
            if patch_cb:
                patch_cb(pg, data)
            mu.mem_map(base + pg, 0x1000)
            mu.mem_write(base + pg, bytes(data))
    return (size + 0xFFF) & ~0xFFF


class ReconEmu:
    def __init__(self, so_bytes, *, exists=False, corrupt_pie=False, dirty_cave=False, wad_present=True):
        self.mu = mu = U.Uc(U.UC_ARCH_ARM64, U.UC_MODE_ARM)
        self.writes = {}
        self.bad = None
        self.dlsym_calls = []
        self.fsys_opens = []
        self.fds = {}
        self.next_fd = 10

        mu.mem_map(STACK_BASE, STACK_SIZE)
        mu.mem_map(RET_SENTINEL, 0x1000)
        mu.mem_write(RET_SENTINEL, struct.pack("<I", 0xD503201F))  # nop

        self.ctor = load_elf_so(mu, so_bytes, LOAD_BASE)

        # Map exact pages from extracted A1 II 4.00 appFw.so and libObj.so
        def patch_appfw(pg, data):
            if corrupt_pie and pg == (APPFW_PIE & ~0xFFF):
                data[APPFW_PIE & 0xFFF] ^= 0x01
            if dirty_cave and pg == (APPFW_CAVE_START & ~0xFFF):
                data[(APPFW_CAVE_START + 0x20) & 0xFFF] = 0xAA

        appfw_span = 0x04D0E000
        map_file_pages(
            mu, APPFW_PATH, APPFW_BASE,
            [APPFW_PLT_DLSYM, APPFW_PIE, APPFW_UI_DRAW, APPFW_SYSMODE, APPFW_CAVE_START],
            patch_cb=patch_appfw,
        )
        libobj_span = 0x00245000
        map_file_pages(
            mu, LIBOBJ_PATH, LIBOBJ_BASE,
            [LIBOBJ_ON_BMP, LIBOBJ_OFF_BMP, LIBOBJ_PREP_RND, LIBOBJ_PREP_SWP, LIBOBJ_SWAP],
        )

        # Mock function stubs page (+ mock BMP_RectangleRecord at +0x800)
        mu.mem_map(STUB_BASE, 0x1000)
        mu.mem_write(STUB_BASE + 0x800, struct.pack("<hhhh", 0, 0, 640, 480))
        self.mock_syms = {
            "GRM_screenGetOnBitmap":         STUB_BASE + 0x010,
            "GRM_bitmapGetRectangle":        STUB_BASE + 0x020,
            "GRM_bitmapGetFormat":           STUB_BASE + 0x030,
            "GRM_bitmapGetRowPixelCount":    STUB_BASE + 0x040,
            "GRM_bitmapGetSize":             STUB_BASE + 0x050,
            "GRM_bitmapGetPhysicalAddress":  STUB_BASE + 0x060,
            "GRM_bitmapWriteLockBits":       STUB_BASE + 0x070,
            "GRM_fbrmLockSwap":              STUB_BASE + 0x080,
            "Fsys_GetMountDrives":           STUB_BASE + 0x090,
            "Fsys_Open":                     STUB_BASE + 0x0A0,
            "Fsys_Close":                    STUB_BASE + 0x0B0,
            "pthread_create":                STUB_BASE + 0x0C0,
        }
        self.addr_to_sym = {v: k for k, v in self.mock_syms.items()}

        maps_txt = (
            f"{APPFW_BASE:x}-{APPFW_BASE + appfw_span:x} r-xp 00000000 b3:0f 101 /usr/lib/appFw.so\n"
            f"{LIBOBJ_BASE:x}-{LIBOBJ_BASE + libobj_span:x} r-xp 00000000 b3:0f 102 /usr/lib/libObj.so\n"
            f"7f80000000-7f80020000 r-xp 00000000 b3:0f 103 /usr/lib/libgpe.so\n"
            f"7f80100000-7f80150000 r-xp 00000000 b3:0f 104 /usr/lib/libInfraFsys.so\n"
        ).encode()

        self.files = {
            "/proc/version": b"Linux version 4.9.337-scel (a1m2 4.00 emu)\n",
            "/proc/cmdline": b"console=ttyS0 memrsv=0x01000000@0x401000000:ex\n",
            "/proc/mounts":  b"tmpfs /tmp_wbshd tmpfs rw,relatime 0 0\n/dev/nflasha10 /tmp vfat rw,sync 0 0\n",
            "/proc/self/maps": maps_txt,
        }
        if exists:
            self.files[RESULT_PATH] = b"existing result\n"

        self.dirs = {
            "/dev": [".", "..", "null", "zero", "dmm", "grm_ma", "mmcb0", "nvme0n1"],
            "/mnt": [".", ".."],
            "/nmnt": [".", ".."],
        }
        self.wad_present = wad_present

        mu.hook_add(U.UC_HOOK_INTR, self.on_svc)
        mu.hook_add(U.UC_HOOK_CODE, self.on_code, begin=APPFW_BASE + APPFW_PLT_DLSYM, end=APPFW_BASE + APPFW_PLT_DLSYM + 4)
        mu.hook_add(U.UC_HOOK_CODE, self.on_code, begin=STUB_BASE, end=STUB_BASE + 0x200)

    def r(self, n):
        return self.mu.reg_read(getattr(A, f"UC_ARM64_REG_X{n}"))

    def ret(self, val):
        self.mu.reg_write(A.UC_ARM64_REG_X0, val & 0xFFFFFFFFFFFFFFFF)
        self.mu.reg_write(A.UC_ARM64_REG_PC, self.r(30))

    def cstr(self, addr):
        b = bytes(self.mu.mem_read(addr, 256))
        return b[:b.index(0)].decode("utf8", "replace")

    def on_code(self, mu, addr, size, _):
        if addr == APPFW_BASE + APPFW_PLT_DLSYM:
            sym = self.cstr(self.r(1))
            self.dlsym_calls.append(sym)
            self.ret(self.mock_syms.get(sym, 0))
            return
        name = self.addr_to_sym.get(addr)
        if not name:
            return
        if name == "GRM_screenGetOnBitmap":
            mu.mem_write(self.r(0), struct.pack("<Q", MOCK_BMP_PTR))
            self.ret(0)
        elif name == "GRM_bitmapGetRectangle":
            # Verified ABI in appFw.so 0x30db6b8: writes const BMP_RectangleRecord* to *out
            mu.mem_write(self.r(1), struct.pack("<Q", STUB_BASE + 0x800))
            self.ret(0)
        elif name == "GRM_bitmapGetFormat":
            mu.mem_write(self.r(1), struct.pack("<I", 2))
            self.ret(0)
        elif name == "GRM_bitmapGetRowPixelCount":
            # Verified ABI in libObj.so 0x0f0c5c: strh w0, [x19] (int16_t)
            mu.mem_write(self.r(1), struct.pack("<h", 640))
            self.ret(0)
        elif name == "GRM_bitmapGetSize":
            # Verified ABI in libObj.so 0x0f04fc: str x0, [x19] (uint64_t)
            mu.mem_write(self.r(1), struct.pack("<Q", 640 * 480 * 4))
            self.ret(0)
        elif name == "GRM_bitmapGetPhysicalAddress":
            mu.mem_write(self.r(1), struct.pack("<Q", 0x480100100))
            self.ret(0)
        elif name == "Fsys_GetMountDrives":
            self.ret(0x00000001)  # Drive A mounted
        elif name == "Fsys_Open":
            path = self.cstr(self.r(0))
            flags = self.r(2) & 0xFFFFFFFF
            self.fsys_opens.append((path, flags))
            if flags != 1:
                self.bad = f"Fsys_Open called with non-RDONLY flags {flags:#x} on {path}"
                mu.emu_stop()
                return
            if self.wad_present and path == "A:/DOOM/FREEDOOM1.WAD":
                mu.mem_write(self.r(1), struct.pack("<Q", MOCK_FSYS_H))
                self.ret(0)
            else:
                self.ret(0xFFFFFFFF)
        elif name == "Fsys_Close":
            self.ret(0)
        else:
            self.ret(0)

    def on_svc(self, mu, intno, _):
        nr = self.r(8)
        if nr == 175:  # geteuid
            mu.reg_write(A.UC_ARM64_REG_X0, 0)
        elif nr == 43:  # statfs
            path = self.cstr(self.r(0))
            if path == "/tmp_wbshd":
                # tmpfs magic 0x01021994, bsize 4096, 16384 blocks (64 MB), 12000 free
                st = struct.pack("<QQQQQ", 0x01021994, 4096, 16384, 12000, 12000).ljust(128, b"\x00")
                mu.mem_write(self.r(1), st)
                mu.reg_write(A.UC_ARM64_REG_X0, 0)
            else:
                mu.reg_write(A.UC_ARM64_REG_X0, (-2) & 0xFFFFFFFFFFFFFFFF)
        elif nr == 56:  # openat
            path = self.cstr(self.r(1))
            flags = self.r(2) & 0xFFFFFFFF
            if flags & 0x3:  # any write flag
                if path != RESULT_PATH or flags != (1 | 0x40 | 0x80):
                    self.bad = f"FORBIDDEN write openat({path!r}, {flags:#x})"
                    mu.emu_stop()
                    return
                if RESULT_PATH in self.files:
                    mu.reg_write(A.UC_ARM64_REG_X0, (-17) & 0xFFFFFFFFFFFFFFFF)  # -EEXIST
                    return
                fd = self.next_fd
                self.next_fd += 1
                self.writes[path] = bytearray()
                self.fds[fd] = ("write", path, 0)
                mu.reg_write(A.UC_ARM64_REG_X0, fd)
            elif flags & 0x4000:  # O_DIRECTORY
                if path in self.dirs:
                    fd = self.next_fd
                    self.next_fd += 1
                    self.fds[fd] = ("dir", pack_dirents(self.dirs[path]), 0)
                    mu.reg_write(A.UC_ARM64_REG_X0, fd)
                else:
                    mu.reg_write(A.UC_ARM64_REG_X0, (-2) & 0xFFFFFFFFFFFFFFFF)
            else:
                if path in self.files:
                    fd = self.next_fd
                    self.next_fd += 1
                    self.fds[fd] = ("read", self.files[path], 0)
                    mu.reg_write(A.UC_ARM64_REG_X0, fd)
                else:
                    mu.reg_write(A.UC_ARM64_REG_X0, (-2) & 0xFFFFFFFFFFFFFFFF)
        elif nr == 63:  # read
            fd, buf, n = self.r(0), self.r(1), self.r(2)
            kind, data, pos = self.fds[fd]
            assert kind == "read"
            chunk = data[pos:pos + n]
            if chunk:
                mu.mem_write(buf, chunk)
            self.fds[fd] = (kind, data, pos + len(chunk))
            mu.reg_write(A.UC_ARM64_REG_X0, len(chunk))
        elif nr == 61:  # getdents64
            fd, buf, n = self.r(0), self.r(1), self.r(2)
            kind, data, pos = self.fds[fd]
            assert kind == "dir"
            chunk = data[pos:pos + n]
            if chunk:
                mu.mem_write(buf, chunk)
            self.fds[fd] = (kind, data, pos + len(chunk))
            mu.reg_write(A.UC_ARM64_REG_X0, len(chunk))
        elif nr == 64:  # write
            fd, buf, n = self.r(0), self.r(1), self.r(2)
            kind, path, _ = self.fds[fd]
            assert kind == "write" and path == RESULT_PATH
            self.writes[path] += bytes(mu.mem_read(buf, n))
            mu.reg_write(A.UC_ARM64_REG_X0, n)
        elif nr == 57:  # close
            self.fds.pop(self.r(0), None)
            mu.reg_write(A.UC_ARM64_REG_X0, 0)
        else:
            self.bad = f"FORBIDDEN/unexpected syscall nr={nr}"
            mu.emu_stop()

    def run(self):
        self.mu.reg_write(A.UC_ARM64_REG_SP, STACK_BASE + STACK_SIZE - 0x1000)
        self.mu.reg_write(A.UC_ARM64_REG_X30, RET_SENTINEL)
        self.mu.emu_start(self.ctor, RET_SENTINEL, count=5_000_000)
        if not self.bad and self.mu.reg_read(A.UC_ARM64_REG_PC) != RET_SENTINEL:
            self.bad = f"constructor did not return cleanly (pc={self.mu.reg_read(A.UC_ARM64_REG_PC):#x})"
        return self.writes.get(RESULT_PATH, b"").decode("utf8", "replace")


def run_once(so_bytes, **kw):
    emu = ReconEmu(so_bytes, **kw)
    text = emu.run()
    return emu, text


def main():
    assert RECON_SO.is_file(), f"Missing {RECON_SO}"
    so_bytes = RECON_SO.read_bytes()
    assert len(so_bytes) < 50000, f"Recon .so too large: {len(so_bytes)}"

    checks = []

    def check(label, cond, detail=""):
        checks.append((label, bool(cond), detail))
        print(f"{'PASS' if cond else 'FAIL'}  {label}" + (f" ({detail})" if detail and not cond else ""))

    # Case 1: Stock A1 II 4.00 with Freedoom WAD on Slot 1
    e1, t1 = run_once(so_bytes)
    check("case1 stock: clean return, no forbidden syscalls", not e1.bad, str(e1.bad))
    check("case1 stock: writes ONLY /tmp_wbshd/readcheck_result.txt", set(e1.writes.keys()) == {RESULT_PATH})
    check("case1 stock: all descriptors closed", not e1.fds)
    check("case1 stock: VERDICT DOOM_RECON_READY & == done", "VERDICT DOOM_RECON_READY" in t1 and "== done" in t1)
    check("case1 stock: cave verified ZERO_OK", "ZERO_OK" in t1)
    check("case1 stock: live OSD 640x480 fmt=2 reported", "OSD_INFO w=640 h=480 fmt=2 row_pixels=640" in t1)
    check("case1 stock: WAD_FOUND A:/DOOM/FREEDOOM1.WAD read-only", "WAD_FOUND A:/DOOM/FREEDOOM1.WAD" in t1 and all(fl == 1 for _, fl in e1.fsys_opens))

    # Case 2: Result file already exists -> no-op
    e2, t2 = run_once(so_bytes, exists=True)
    check("case2 exists: clean return, zero writes, zero dlsym", not e2.bad and not e2.writes and not e2.dlsym_calls)

    # Case 3: Foreign appFw.so guard mismatch -> skips dlsym & reports NOT_READY
    e3, t3 = run_once(so_bytes, corrupt_pie=True)
    check("case3 guard mismatch: clean return, skips dlsym, NOT_READY",
          not e3.bad and not e3.dlsym_calls and "MISMATCH" in t3 and "VERDICT DOOM_RECON_NOT_READY" in t3)

    # Case 4: Dirty cave -> reports DIRTY & NOT_READY
    e4, t4 = run_once(so_bytes, dirty_cave=True)
    check("case4 dirty cave: reports DIRTY and NOT_READY",
          not e4.bad and "DIRTY" in t4 and "VERDICT DOOM_RECON_NOT_READY" in t4)

    passed = sum(1 for _, ok, _ in checks if ok)
    print(f"\nRecon emulation: {passed}/{len(checks)} checks passed (binary size {len(so_bytes)} bytes)")
    return 0 if passed == len(checks) else 1


if __name__ == "__main__":
    sys.exit(main())
