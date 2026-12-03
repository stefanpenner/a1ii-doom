# DOOM on Sony α1 II (`ILCE-1M2`, Firmware 4.00)

An experimental **RAM-only** port of [doomgeneric](https://github.com/ozkl/doomgeneric) for the **Sony Alpha 1 II (ILCE-1M2, Ver. 4.00)** over USB service mode—plus a native macOS `1024×682` SDL2 simulator sharing the exact same input state machine and scaler.

> **Safety & Status:** 100% **RAM-only** (no flash writes, no firmware modifications, no start-up loader—pulling the battery restores stock firmware). Static firmware RE, AArch64 cross-builds, 73/73 Unicorn/CT6 emulation checks, and macOS SDL2 simulation all pass. **Not yet tested on physical A1 II hardware**—run the strictly read-only recon probe first.

![DOOM on Sony A1 II Demo](media/doom_a1ii_demo.gif)

*[Download full-resolution 1024×682 35fps MP4 demo](media/doom_a1ii_demo.mp4)*

| Simulated Live View (`C3+C4` to Toggle) | Freedoom Phase 1 Title | E1M1 3D Gameplay (`3×` Integer Scaled) |
|---|---|---|
| ![Live View](media/liveview.png) | ![Title](media/title.png) | ![Gameplay](media/gameplay.png) |

---

## How It Works

1. **USB Service Mode (RAM-Only):** Authenticates via Sony's Senser USB service protocol (the same `libJiritsu.so` / `adj_cmd_set_file2` `dlopen` route used by `a1ii-open-gate-test`) and immediately deletes `/tmp/jiritsu/libJit.so` after each step.
2. **Input Hook (`appFw.so` `0x01D22164`):** Guard-checked hook in `presenter_controller_manager::process_input_event` using the 1,872-byte zero cave (`0x04D0D8B0`). Pressing **`C3 + C4`** toggles DOOM on/off; while active, all camera button events are swallowed to `NOOP` (`0x020F00BC`) so menus and controls never fire in the background.
3. **Display (`libObj.so` `640×480` Hardware-Scaled OSD):** A1 II Linux (`4.9.337-scel`, glibc `2.25`) has no `/dev/fb0` or DRM; DOOM renders into Sony's `libObj.so` `GRM_bitmapWriteLockBits` OSD surface (`RGBA8888` / `RGBA4444`, double-buffered swap).
4. **Read-Only SD Card WAD (`libInfraFsys.so` PrFILE2):** Loads `freedoom1.wad` or your own `doom1.wad` strictly read-only (`O_RDONLY`) from `A:/DOOM/` or `B:/DOOM/` via Sony's PrFILE2 API. No copyrighted WADs or Sony firmware files are included in this repository.

---

## Quick Start

### 1. Play on macOS (`1024×682` Simulator)
Requires Homebrew SDL2 (`brew install sdl2`) and Python 3:

```bash
python3 doom_a1ii/tools/fetch_freedoom.py   # downloads BSD-licensed Freedoom Phase 1
./doom_a1ii/build_mac_sim.sh
./doom_a1ii/build/doom_a1ii_sim --start-liveview
```

**Simulator Controls:** `Tab` = `C3+C4` Toggle Live View ↔ DOOM · `Arrows/WASD` = D-pad · `Space/F` = Fire (`AF-ON`) · `E` = Use (`AEL`) · `Q/D` = Strafe (`Fn`/`Play`) · `[` / `]` or `1–7` = Weapons · `Esc/M` = Menu.

### 2. Offline Verification & Emulation (73/73 Checks)
```bash
python3 doom_a1ii/tests/test_emu_recon.py
python3 doom_a1ii/tools/doom_recon_run.py --selftest
python3 doom_a1ii/tests/test_emu_doom_hook.py
```

### 3. Physical A1 II (Firmware 4.00, RAM-Only over USB)
Set **USB Connection Mode: Mass Storage (MSC)** and **USB Power Supply: Off**, place `freedoom1.wad` at `DOOM/freedoom1.wad` on Slot 1 SD/CFexpress card, and **always run the read-only recon probe first**:

```bash
# Step 1: Strictly read-only hardware recon (writes nothing to camera memory)
python3 doom_a1ii/tools/doom_recon_run.py --go --firmware-shown 4.00

# Step 2: RAM-only install (undone by putback or pulling the battery)
python3 doom_a1ii/tools/doom_camera_run.py install --go --writes-memory --firmware-shown 4.00
python3 doom_a1ii/tools/doom_camera_run.py putback --go --writes-memory --firmware-shown 4.00
```

### Running from a Phone
- **Android (USB-C OTG):** Supported via **Termux + `termux-usb`** (`pkg install python libusb`, grant USB permission, run the Python scripts above with **USB Power Supply: Off** on the camera), or by packaging the same 16 KB chunked USB protocol into an Android `UsbManager` APK (see `android/` from upstream `a1ii-open-gate-test`).
- **iOS / iPhone:** Not supported—iOS restricts raw vendor-specific `libusb` bulk transfers for third-party apps.

For full firmware reverse-engineering details and build instructions, see [doom_a1ii/README.md](doom_a1ii/README.md) and [doom_a1ii/docs/A1M2_RE_MAP.md](doom_a1ii/docs/A1M2_RE_MAP.md).

---

## Credits & Licenses

This is an unofficial, experimental research project—**not affiliated with or endorsed by Sony Corporation or id Software**. No Sony firmware binaries or copyrighted game assets are distributed here.

- **[ArcaneLantern/a1ii-open-gate-test](https://github.com/ArcaneLantern/a1ii-open-gate-test)** (GPLv3) — Original A1 II Ver. 4.00 RAM-only USB service runner (`CT1`/`CT6`), `process_input_event` hook research, and [AGENTS.md](AGENTS.md) camera safety rules.
- **[ma1co/Sony-PMCA-RE](https://github.com/ma1co/Sony-PMCA-RE)** (MIT) — Sony Senser USB service-mode library (vendored under `windows/tools/third_party/sony-pmca-re`).
- **[ozkl/doomgeneric](https://github.com/ozkl/doomgeneric)** (GPLv2) — Portable DOOM engine (vendored under `doom_a1ii/third_party/doomgeneric`).
- **[Freedoom](https://freedoom.github.io/)** (BSD-3-Clause) — Free IWAD used in screenshots/demos (fetched separately via `fetch_freedoom.py`).
- **[DavidBuchanan314/fwtool.py](https://github.com/DavidBuchanan314/fwtool.py)** — Offline CXD90057 firmware unpacking tool used during clean-room static analysis.
