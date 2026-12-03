# DOOM on Sony A1 II (ILCE-1M2, Firmware 4.00)

RAM-only `doomgeneric` port for the Sony A1 II (`ILCE-1M2`, firmware `4.00`), accompanied by a native macOS 1024×682 SDL2 simulator sharing the exact same input mapper and integer scaler, a strictly read-only USB service-mode recon probe, and a full Unicorn AArch64 emulation test suite.

## Safety & Honesty Status

> **STRICT RAM-ONLY DESIGN (`AGENTS.md`):** Nothing in this project installs a start-up loader, touches `/etc/ld.so.preload`, `/setting/*`, `Backup.bin`, or any flash partition. All camera modifications live solely in RAM inside `im.elf` (`appFw.so` copy-on-write pages + anonymous `mmap` control block + `/tmp_wbshd` tmpfs) and disappear completely on a battery pull or clean putback. SD/CFexpress card access is **strictly read-only WAD data only** (`Fsys_Open(..., 0x1)`).

### Verification Matrix (Honest Status)

| Component | Static Firmware RE | Compiled | Emulated / Simulated | Physical A1 II Hardware |
|---|---:|---:|---:|---:|
| `appFw.so` hook (`0x01d22164`), zero-tail cave (`0x04d0d8b0..0x04d0e000`), PLT/GOT, button event table (26,071 entries) | **Verified** | N/A | **Verified** (Unicorn 54/54) | **NOT YET RUN** |
| `libObj.so` GRM/FBRM OSD pipeline (`640×480`, fmt 1 RGBA4444 / fmt 2 ABGR8888, uncached `/dev/mem O_SYNC`) | **Verified** | **Built** | **Verified** (ABI mocked in Unicorn) | **NOT YET RUN** |
| `libInfraFsys.so` PrFILE2 read-only SD/CFexpress (`A:/`, `B:/`, `Fsys_Open(..., 1)`) | **Verified** | **Built** | **Verified** (mocked in Unicorn) | **NOT YET RUN** |
| `libJit_a1m2_doom_recon.so` (16,064 B, strictly read-only) | **Verified** | **Built** | **10/10 Unicorn + 9/9 CT6 USB selftest** | **NOT YET RUN** |
| `doom_a1m2.so` (683,392 B, AArch64 `GLIBC_2.17 <= 2.25`) | **Verified** | **Built** | ABI/ELF/exports verified | **NOT YET RUN** |
| `libJit_a1m2_doom_install.so` (8,656 B) & `libJit_a1m2_doom_putback.so` (7,104 B) | **Verified** | **Built** | **54/54 Unicorn** (install, guard refusal, 75-event swallow, rollback, byte-for-byte putback) | **NOT YET RUN** |
| Native macOS 1024×682 SDL2 simulator (`doom_a1ii_sim`) | N/A | **Built** | **Verified** (title, E1M1 3D gameplay, Live View HUD PNGs visually inspected) | N/A |

---

## Key Reverse-Engineered A1 II 4.00 Findings

Full disassembly evidence and tables live in [`docs/A1M2_RE_MAP.md`](docs/A1M2_RE_MAP.md) and [`include/a1m2_400_addrs.h`](include/a1m2_400_addrs.h).

1. **Display / OSD Pipeline (`libObj.so` GRM/FBRM/UXEngine):**
   - The A1 II kernel (`4.9.337-scel`) has **no `/dev/fb*`, DRM, Wayland, or DirectFB**.
   - The OSD plane is **`640×480`** (hardware-scaled onto the `1024×682` rear LCD), owned by `/usr/lib/libObj.so`.
   - `GRM_bitmapWriteLockBits(bmp, -1, &vaddr)` returns a CPU pointer backed by `/dev/mem` opened `O_RDWR | O_SYNC` (uncached/write-combining).
   - Pixel formats: `1` = 16-bit LE `RGBA4444` (`0xRGBA`), `2` = 32-bit LE `RGBA8888` (`0xRRGGBBAA`, bytes `[A, B, G, R]`).
   - Primary presentation path uses guard-verified `libObj.so` double-buffered FBRM swap (`+0x0f5174` / `+0x0f52e8` / `+0x0f5208` / `+0x0f5230`), with automatic fallback to exported-only `GRM_fbrmLockSwap` + `GRM_screenGetOnBitmap`, then `/dev/fb0`.
2. **Input Interception (`appFw.so` `process_input_event` @ `0x01d22164`):**
   - 4 stock guard words verified: `0xd11203ff, 0xa9ba7bfd, 0x910003fd, 0xa90153f3`.
   - 1,872-byte all-zero executable cave at `0x04d0d8b0..0x04d0e000` (end of `PT_LOAD[0]`).
   - Toggle combo: hold **C3** (`0x02150006`) + press **C4/Delete** (`0x02030000`).
   - While DOOM is active, **all** camera hardware events are pushed to the lock-free event ring and rewritten to `NOOP` (`0x020f00bc`, `EVENT_FUNC_CUSTOM_NOT_SET_ON`) so Sony's camera menus and controls never fire in the background.
3. **SD / CFexpress WAD Storage (`libInfraFsys.so` PrFILE2):**
   - Cards are **not** Linux VFS-mounted at `/mnt` during normal operation; they are accessed in userspace via Sony's PrFILE2 (`libInfraFsys.so`) using drive prefixes `A:/` (Slot 1) and `B:/` (Slot 2) with `Fsys_Open(path, &h, 1 /* RDONLY */)`.
   - `/tmp_wbshd` is `tmpfs` (RAM disk); `/tmp` is eMMC flash (`/dev/nflasha10`). All runtime staging and logs stay strictly on `/tmp_wbshd`.

---

## Directory Layout

```
doom_a1ii/
├── README.md
├── docs/A1M2_RE_MAP.md                 # Complete A1 II 4.00 firmware RE report
├── include/
│   ├── a1m2_400_addrs.h                # Verified offsets, guards, GRM/Fsys symbols, button event IDs
│   ├── a1m2_doom_shared.h              # Shared control block ABI, key mapper, 3x/2x scalers & bezel
│   └── a1m2_wad.h                      # Read-only PrFILE2 + POSIX WAD locator API
├── src/
│   ├── a1m2_doom_shared.c              # Shared input state machine & 1024x682 / 640x480 blitters
│   ├── w_file_a1m2.c                   # Strictly read-only PrFILE2 + POSIX WAD backend
│   ├── doomgeneric_a1m2.c              # A1 II camera DOOM runtime (doom_a1m2.so)
│   ├── a1m2_doom_loader.c              # Freestanding RAM-only install & putback libJit helpers
│   └── doomgeneric_mac_sim.c           # Native macOS 1024x682 SDL2 simulator
├── probe/
│   ├── doom_recon.c                    # Strictly read-only AArch64 camera recon helper
│   └── build_recon.sh                  # Builds build/libJit_a1m2_doom_recon.so (< 50 KB)
├── tools/
│   ├── fetch_freedoom.py               # Reproducible SHA-256-pinned Freedoom Phase 1 downloader
│   ├── build_a1m2_doom.py              # Builds doom_a1m2.so, cave stub, install/putback helpers & manifest
│   ├── doom_recon_run.py               # CT6 USB runner & Unicorn selftest for recon probe
│   └── doom_camera_run.py              # Safety-gated RAM-only USB launch / putback CLI
├── tests/
│   ├── test_emu_recon.py               # Unicorn emulation suite for doom_recon (10 checks)
│   └── test_emu_doom_hook.py           # Unicorn emulation suite for install/hook/putback (54 checks)
├── third_party/doomgeneric/            # Unmodified upstream ozkl/doomgeneric (GPL-2.0 / MIT)
├── build_mac_sim.sh                    # Builds native macOS SDL2 simulator
└── build/                              # Pinned AArch64 binaries + manifest.json
```

---

## Quick Start

### 1. Fetch Freedoom Phase 1 IWAD (outside git)

```bash
/Users/stef/src/ArcaneLantern/a1ii-work/venv/bin/python doom_a1ii/tools/fetch_freedoom.py
```

For the physical camera, copy `freedoom1.wad` (or `doom1.wad`) onto a FAT/exFAT SD or CFexpress card (Slot 1 `A:/` or Slot 2 `B:/`) at:
- `DOOM/FREEDOOM1.WAD` (preferred) or `DOOM/DOOM1.WAD` or root `FREEDOOM1.WAD` / `DOOM1.WAD`.

### 2. Build & Run the Native macOS 1024×682 SDL2 Simulator

```bash
# Build native arm64 macOS simulator
./doom_a1ii/build_mac_sim.sh

# Interactive play (auto-detects ../a1ii-work/freedoom1.wad)
./doom_a1ii/build/doom_a1ii_sim

# Start in simulated A1 II Live View HUD (press Tab to trigger C3+C4 chord)
./doom_a1ii/build/doom_a1ii_sim --start-liveview

# Headless PNG smoke tests (no GUI window required)
./doom_a1ii/build/doom_a1ii_sim --screenshot /tmp/doom_title.png --frames 45
./doom_a1ii/build/doom_a1ii_sim --screenshot /tmp/doom_e1m1.png --auto-start --frames 120
```

**Simulator / Hardware Control Mapping:**

| Action | Sony A1 II Hardware Control | Event ID (`_ON` / `_OFF`) | macOS Simulator Key |
|---|---|---|---|
| Toggle DOOM / Camera | Hold **C3** + press **C4 (Trash)** | `0x02150006` + `0x02030000` | `Tab` |
| Move / Turn | **D-Pad** or **Multi-Selector** | `0x02010000..0b`, `0x02010011..2b` | `Arrow Keys` / `W`,`S` |
| Fire | **AF-ON** / **C1** / **Center** | `0x02150017/18`, `0x02150000/01` | `Space` / `F` / `Return` |
| Use / Open Door | **AEL** / **C2** / **Joy Press** | `0x02150014/15`, `0x02150003/04` | `E` |
| Strafe Left / Right | **Fn** / **Playback** | `0x02020000/01`, `0x02020003/04` | `Q` or `A` / `D` |
| Run | **C5** / **Movie REC** | `0x02150009/0a`, `0x0215000f/10` | `Shift` |
| Menu / Escape | **MENU** | `0x0201000f/10` | `Esc` / `M` |
| Weapon Select | **Front / Rear Dial** | `0x02050002..05` | `[` / `]` or `1`–`7` |
| Automap | **C3** (while DOOM active) | `0x02150006/07` | — |

### 3. Build AArch64 Camera Binaries & Run Full Unicorn Emulation Suite

```bash
PY=/Users/stef/src/ArcaneLantern/a1ii-work/venv/bin/python

# Build strictly read-only recon helper (< 50 KB)
./doom_a1ii/probe/build_recon.sh

# Build doom_a1m2.so, cave stub, RAM-only install & putback helpers, and manifest.json
$PY doom_a1ii/tools/build_a1m2_doom.py

# Run all offline Unicorn emulation & CT6 USB transport self-tests
$PY doom_a1ii/tests/test_emu_recon.py
$PY doom_a1ii/tools/doom_recon_run.py --selftest
$PY doom_a1ii/tests/test_emu_doom_hook.py
```

### 4. Physical Camera USB Workflow (Run Recon First!)

Always run the **strictly read-only recon probe** first on a physical ILCE-1M2 4.00 to verify live OSD pixel format, `/tmp_wbshd` free space, guard words, and PrFILE2 WAD detection before attempting any RAM-only hook install:

```bash
PY=/Users/stef/src/ArcaneLantern/a1ii-work/venv/bin/python

# Step 0: Verify build artifact SHA-256 pins & dry-run plans
$PY doom_a1ii/tools/doom_camera_run.py status
$PY doom_a1ii/tools/doom_recon_run.py --dry-run

# Step 1: Run strictly READ-ONLY recon probe over USB service mode
$PY doom_a1ii/tools/doom_recon_run.py --go --firmware-shown 4.00

# Step 2: Dry-run or install RAM-only DOOM runtime + appFw.so hook
$PY doom_a1ii/tools/doom_camera_run.py install --dry-run
$PY doom_a1ii/tools/doom_camera_run.py install --go --writes-memory --firmware-shown 4.00

# Step 3: Clean RAM-only putback (restores appFw.so byte-for-byte; or pull battery)
$PY doom_a1ii/tools/doom_camera_run.py putback --go --writes-memory --firmware-shown 4.00
```
