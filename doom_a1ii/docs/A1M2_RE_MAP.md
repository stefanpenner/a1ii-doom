# Sony A1 II (ILCE-1M2) Firmware 4.00 — Reverse Engineering Map

**Target Firmware Source:** `/Users/stef/src/ArcaneLantern/a1ii-work/extracted/a1m2_400/firmware.tar_unpacked/0700_part_image/dev/`
**Target Architecture:** AArch64 (`EM_AARCH64`, little-endian), Linux kernel `4.9.337-scel SMP preempt mod_unload aarch64` (from `grm_ma.ko` `vermagic`), GNU libc `2.25` (`/lib/libc-2.25.so`), dynamic linker `/lib/ld-linux-aarch64.so.1` (`im.elf` `PT_INTERP`).

---

## Partition & Runtime Mount Overview

Verified directly from `nflasha7_unpacked/sbin/init`, `sbin/init2`, `sbin/initrc/fstab`, `sbin/initrc/fstab.ext`, and `sbin/initrc/fstab.root`:

| Device | Mountpoint | FS | Mount Options | Notes |
|---|---|---|---|---|
| `/dev/nflasha7` | `/` | `ext2` | `ro,nodiratime,noatime,sync` | Root filesystem (busybox, glibc 2.25, `/sbin/init*`, `/kmod`) |
| `/dev/nflasha15` | `/usr` | `ext2` | `ro,nodiratime,noatime,sync` | Main userspace (`/usr/bin/im.elf`, `/usr/lib/appFw.so`, `/usr/lib/libObj.so`, `/usr/kmod/*.ko`) |
| `none` | `/tmp_wbshd` | `tmpfs` | rw (RAM disk) | Mounted by `/sbin/init2`: `mount -t tmpfs none /tmp_wbshd` |
| `/dev/nflasha10` | `/tmp`, `/etc`, `/var` | `vfat` | `rw,nodiratime,noatime,sync,posix_attr` | **WARNING: `/tmp` IS FLASH (`nflasha10`), NOT A RAM DISK!** |
| `/dev/nflasha2` | `/setting` | `vfat` | `rw,nodiratime,noatime,sync,posix_attr` | Camera boot & settings (`DmmCfg.bin`, `dmode`, etc.) |
| `/dev/nflasha3` | `/system` | `vfat` | `rw,nodiratime,noatime,sync,posix_attr` | `vmlinux.bin`, `initrd.img`, coprocessor images |
| `/dev/nflasha8` | `/cp` | `vfat` | `rw,nodiratime,noatime,sync,posix_attr` | Coprocessor firmware (`cpapp-b.bin`, `SysSound.bin`, etc.) |

---

## Area 1: Display / OSD Rendering Path (1024×682 Rear LCD & 640×480 OSD Plane)

### 1.1 Graphics Libraries & Kernel Modules Inventory

Exhaustive inventory of `nflasha15_unpacked/lib/`, `nflasha7_unpacked/lib/`, `nflasha7_unpacked/kmod/`, `nflasha15_unpacked/kmod/`, and `nflasha3_unpacked/vmlinux.bin`:

- **Absent standard Linux graphics stacks (verified 0 occurrences):** No `libdrm`, no `wayland`, no `directfb`, no `cairo`, no `skia`, no `EGL`/`GLES` libraries in `/usr/lib` (`insmod_drv2` attempts `insmod /usr/kmod/grm_gles.ko` which does not exist in `nflasha15_unpacked/kmod/`), and **no `/dev/fb0` or `/dev/fb*` framebuffer driver** (`vmlinux.bin` has 0 occurrences of `/dev/fb` and `fb0`).
- **Actual Sony Display/OSD Graphics Stack:**
  1. **`/usr/lib/libObj.so`** (`2,893,088` bytes, SHA-256 `9e5dd2479083304ff4d7c82072bea39e890e37640381d8d312cf1766a4bb3b7e`) — Loaded dynamically by `/usr/bin/im.elf` (`im.elf` string at `0x7e2e`: `"/usr/lib/libObj.so"`). Implements:
     - **GRM** (Graphics Resource Manager): `GRM_bitmap*`, `GRM_screen*`, `GRM_fbrm*`, `GRM_gperm*` (29 exported `GRM_*` symbols).
     - **FBRM** (`grm::FrameBuffer`, `grm::ExternalOSDIF`, `grm::OSDPin`): manages double-buffered physical OSD framebuffers allocated from DMM (`dmm.ko`) and sends OSD frame updates (`MpOsdTransSetMpOsdData` / `VDTIF_UpdateOsd`) via `osal_uipc` (`osal_uipc.ko`) to the video/display coprocessor.
     - **UXEngine** (`ux::core::GraphicsSystemCore`, `ux::gfxeng::GraphicsEngine`, `ux::wgtsys::WidgetSystem`, 69 exported `gfxeng` symbols).
  2. **`/usr/lib/libgpe.so`** (`106,520` bytes) — Low-level 2D GPE (Graphics Processing Engine) command-buffer library (`mpgpe::GpermFillRect`, `mpgpe::GpermBitBlit`, `mpgpe::GpermFinish`, `GpeInit`). Called by `libObj.so`'s `GRM_gpermFillrect` (`0x103674`) and `GRM_gpermRectblit` (`0x103840`).
  3. **`/usr/kmod/grm_ma.ko`** & **`/usr/kmod/dmm.ko`** — Kernel memory allocator (`grm_ma`) and Dynamic Memory Manager (`dmm`, configured by `/setting/DmmCfg.bin`).
  4. **`/usr/lib/appFw.so`** — Imports `GRM_*`, `UXEngine::gfxeng()`, and `ux::gfxeng::GraphicsEngine::drawFramebuffer()` via `.rela.plt` (resolved from already-loaded `libObj.so`).

### 1.2 Verified OSD Framebuffer Dimensions & Pixel Formats

#### OSD Plane Resolution: **640 × 480** (hardware-scaled to the 1024×682 Rear LCD)

Unbroken static call chain inside `libObj.so` proving the OSD plane dimensions:
1. `libObj.so` `0x15d564` (UXEngine startup) calls `0x172f6c` (`UXEngine::initialize`) with hardcoded constants:
   ```asm
   0x15d584: mov w2, #0x1e0   ; height = 480
   0x15d588: mov w1, #0x280   ; width  = 640
   0x15d590: bl  #0x172f6c    ; UXEngine::initialize(..., width=640, height=480, ...)
   ```
2. `0x172f6c` -> `0x171438` -> `0x1703a8` (`CreateFramebuffer`) -> `0x15fb34` -> `0x156ab0` (`GraphicsSystemCore::Initialize`) -> `0x111d70` -> `0x111d38` -> `0x0f4ffc(width, height, format=1)` -> `0x0f4720` -> `0x0f4cc4` (the **sole** writer of `grm::FrameBuffer` width/height in `libObj.so`).
3. Independently corroborated in `appFw.so` `0x30db820..0x30db83c` (`sequence_remote_osd` RGBA buffer clear):
   ```asm
   0x030db828: mov w2, #-0x1000000      ; 0xFF000000 (RGBA opaque black)
   0x030db834: cmp x1, #0x12c, lsl #12  ; 0x12c000 == 1,228,800 == 640 * 480 * 4 bytes
   ```
- Note: `GRM_fbrmSetScreenPreference(pref)` (`0x0f5090`) switches pixel depth between format `1` (16-bit) and format `2` (32-bit); `setScreenRotate` (`0x0f4cd8`) swaps width/height (`480×640`) for vertical/portrait rotation. Runtime code should always query `GRM_bitmapGetRectangle`, `GRM_bitmapGetFormat`, and `GRM_bitmapGetRowPixelCount` dynamically.

#### Verified Pixel Formats (100% Proven from Disassembly)

1. `BMP_PixelFormatToBytesPerPixel` table in `libObj.so` at `0x1e1d78` (`0x0f0914`):
   - `format == 1` -> **2 bytes/pixel**
   - `format == 2` -> **4 bytes/pixel**
2. Exact channel order proven from `appFw.so` `0x030db730` (`model::sequence_remote_osd::swap_abgr_to_rgba`, string at `0x047faa10`):
   - Destination RGBA buffer clear (`0x030db828`): `0xFF000000` (LE bytes `[00, 00, 00, FF]` = `[R, G, B, A]`).
   - **`format == 1` (`0x030db754..0x030db7ac`):** Expands low/high nibbles of each byte, interleaves (`zip1`/`zip2`), and executes `rev32 v0.16b, v1.16b` to produce `[R, G, B, A]`.
     - As a little-endian `uint16_t`: **`(R4 << 12) | (G4 << 8) | (B4 << 4) | A4`** (`0xRGBA`).
     - In memory byte order: `[ (B4 << 4) | A4, (R4 << 4) | G4 ]`.
   - **`format == 2` (`0x030db7b0..0x030db7dc`):** Executes `rev32 v0.16b, v0.16b` on 32-bit pixels to convert to `[R, G, B, A]`.
     - In memory byte order: **`[A, B, G, R]`** (**ABGR8888**).
     - As a little-endian `uint32_t`: **`(R << 24) | (G << 16) | (B << 8) | A`** (`0xRRGGBBAA`).

### 1.3 Double-Buffered `grm::FrameBuffer` Internals & Cacheability

Disassembly of `libObj.so` `0x0f4b40..0x0f4f20`:
- `grm::FrameBuffer` (`sizeof == 0xa0`, pointed to by `FBRM_singleton + 0x08`):
  - Allocates **two** physical buffers via DMM (`id = 0x403`, offset `+0x100`) at `0x0f459c..0x0f45a8` / `0x0f4b40`.
  - Slot 0 (`+0x20`, size `0x20`) and Slot 1 (`+0x40`, size `0x20`) each hold a `GRM_Bitmap` handle (`+0x00`) and physical address (`+0x18`).
  - `+0x60`: `bool dirty`
  - `+0x68`: `onBuffer*` (front / currently displayed buffer) -> returned by `GRM_screenGetOnBitmap` (`0x0f5314`)
  - `+0x70`: `offBuffer*` (back / draw target buffer) -> returned by internal `GRM_screenGetOffBitmap` (`0x0f52e8`)
  - `+0x78`: `bool swapLocked`
  - `+0x80`, `+0x90`: two mutexes locked by `GRM_fbrmLockSwap` (`0x0f53b8`) and unlocked by `GRM_fbrmUnlockSwap` (`0x0f53d4`).
  - `0x0f4ed4` (`FrameBuffer::swap`): `ldp x0, x1, [x19, #0x68]; stp x1, x0, [x19, #0x68]` (atomic swap under mutexes).
- **CPU Mapping & Cacheability (Verified!):**
  - Both `ma` (`libObj.so` `0x104cc4..0x104cd0`) and `BitmapBase` (`libObj.so` `0x0f0d84..0x0f0d8c`) open `/dev/mem` (`0x1d8040`) with flags `0x101002` (`mov w0, #0x1002; movk w0, #0x10, lsl #16`), which on Linux AArch64 is **`O_RDWR | O_SYNC`**.
  - `mmap(NULL, size, PROT_READ|PROT_WRITE, MAP_SHARED, fd, phys_aligned)` (`0x0fb320..0x0fb354`) therefore maps the OSD physical buffers as **non-cached / write-combining** (`pgprot_noncached`).
  - `GRM_bitmapWriteLockBits(bmp, -1, &vaddr)` (`0x0fd180` -> `Bitmap::writeLockBits` `0x0f28b0`) acquires the bitmap rw-lock (`timeout_ms = -1` waits indefinitely via `pthread_cond_wait`) and writes the mapped CPU pointer `[bmp + 0x10]` to `*vaddr`. No separate cache flush ioctl is needed after CPU writes.

### 1.4 Verified `libObj.so` Display/OSD Function Table

`libObj_base` at runtime = `(uintptr_t)dlsym(RTLD_DEFAULT, "GRM_screenGetOnBitmap") - 0x000f5314`.

| Function | `libObj.so` Offset | Exported? | Signature / Notes |
|---|---|---|---|
| `GRM_fbrmSetScreenPreference` | `0x000f5090` | **Yes** | `int32_t (uint32_t pref)` — `1`=16bpp ABGR4444, `2`=32bpp ABGR8888 |
| `GRM_fbrmPrepareRendering` | `0x000f5174` | No (internal) | `int32_t (void)` — updates FB if dirty, locks FBRM mutex |
| `GRM_fbrmWaitForReadyToRender` | `0x000f51c8` | No (internal) | `int32_t (void)` — checks `ExternalOSDIF` ready |
| `GRM_fbrmPrepareSwap` | `0x000f5208` | No (internal) | `int32_t (void)` — notifies `ExternalOSDIF` (`0xf48bc(fbrm, 1)`) |
| `GRM_fbrmSwap` | `0x000f5230` | No (internal) | `int32_t (void*, void*, void*, const a1m2_bmp_rect_t *rect)` — swaps on/off buffers, sends `MpOsdTransSetMpOsdData` via UIPC, unlocks FBRM, fires `DrawCompletionCb` |
| `GRM_fbrmCancelSwap` | `0x000f5270` | No (internal) | `int32_t (void)` — cancels pending swap & unlocks FBRM |
| `GRM_screenIsDirty` | `0x000f52b0` | **Yes** | `int32_t (uint8_t *dirty_out)` |
| `GRM_screenGetOffBitmap` | `0x000f52e8` | No (internal) | `int32_t (void **bmp_out)` — gets backbuffer `GRM_Bitmap` |
| `GRM_screenGetOnBitmap` | `0x000f5314` | **Yes** | `int32_t (void **bmp_out)` — gets frontbuffer `GRM_Bitmap` |
| `GRM_fbrmLockSwap` | `0x000f53b8` | **Yes** | `int32_t (void)` — locks both `FrameBuffer` swap mutexes |
| `GRM_fbrmUnlockSwap` | `0x000f53d4` | **Yes** | `int32_t (void)` — unlocks both `FrameBuffer` swap mutexes |
| `GRM_fbrmRegisterDrawCompletionCb` | `0x000f541c` | **Yes** | `int32_t (void (*cb)(void *ctx), void *ctx)` |
| `GRM_bitmapGetRectangle` | `0x000fd018` | **Yes** | `int32_t (void *bmp, a1m2_bmp_rect_t **rect_out)` (`left,top,width,height` i16) |
| `GRM_bitmapGetSize` | `0x000fd0bc` | **Yes** | `int32_t (void *bmp, size_t *bytes_out)` |
| `GRM_bitmapGetFormat` | `0x000fd0d0` | **Yes** | `int32_t (void *bmp, uint32_t *fmt_out)` (`1` or `2`) |
| `GRM_bitmapGetPhysicalAddress` | `0x000fd130` | **Yes** | `int32_t (void *bmp, uint64_t *phys_out)` |
| `GRM_bitmapReadLockBits` | `0x000fd158` | **Yes** | `int32_t (void *bmp, int32_t timeout_ms, const void **ptr_out)` |
| `GRM_bitmapReadUnlockBits` | `0x000fd16c` | **Yes** | `int32_t (void *bmp)` |
| `GRM_bitmapWriteLockBits` | `0x000fd180` | **Yes** | `int32_t (void *bmp, int32_t timeout_ms, void **ptr_out)` |
| `GRM_bitmapWriteUnlockBits` | `0x000fd194` | **Yes** | `int32_t (void *bmp)` |
| `GRM_bitmapGetRowPixelCount` | `0x000fd32c` | **Yes** | `int32_t (void *bmp, int16_t *stride_pixels_out)` |
| `GraphicsEngine::drawFramebuffer` | `0x0017151c` | **Yes** | Called once by `appFw.so` at `0x01683434` (`_ZN2ux6gfxeng14GraphicsEngine15drawFramebufferEv`) |

### 1.5 Recommended Frame Presentation Strategies for Doom

1. **Primary (Tear-Free Double-Buffered Swap — mirrors Sony `UXEngine`):**
   - Verify `libObj.so` guard words, compute internal FBRM function pointers from `libObj_base`.
   - While Doom owns the screen, suppress Sony's UI thread redraws (e.g. gate `appFw.so` `0x01683434` or hook `drawFramebuffer`).
   - Per frame:
     1. `GRM_fbrmPrepareRendering()` (`+0x0f5174`)
     2. `GRM_screenGetOffBitmap(&bmp)` (`+0x0f52e8`)
     3. Query `rect`, `fmt`, `stride` (`GRM_bitmapGetRectangle`/`GetFormat`/`GetRowPixelCount`)
     4. `GRM_bitmapWriteLockBits(bmp, -1, &fb)`
     5. Blit Doom's 320×200 (scaled 2× to 640×400 centered with 40px top/bottom bars, or stretched to 640×480) into `fb` using `a1m2_pack_fmt1_rgba4444` (if `fmt == 1`) or `a1m2_pack_fmt2_abgr8888` (if `fmt == 2`) with `alpha = 0xFF` (opaque, covering live-view video underneath!)
     6. `GRM_bitmapWriteUnlockBits(bmp)`
     7. `GRM_fbrmPrepareSwap()` (`+0x0f5208`)
     8. `GRM_fbrmSwap(NULL, NULL, NULL, &dirty_rect)` (`+0x0f5230`) — swaps front/back and sends `MpOsdTransSetMpOsdData` via UIPC to the display hardware.
2. **Fallback (Exported-Symbols-Only Direct Front-Buffer Write):**
   - `GRM_fbrmLockSwap()` -> `GRM_screenGetOnBitmap(&bmp)` -> `GRM_bitmapWriteLockBits(bmp, -1, &fb)` -> blit -> `GRM_bitmapWriteUnlockBits(bmp)` -> `GRM_fbrmUnlockSwap()`.
   - Uses zero internal `libObj.so` offsets, **but requires runtime recon** to verify whether the OSD DMA continuously rescans `onBitmap` or only latches on `MpOsdTransSetMpOsdData`.

---

## Area 2: Complete Hardware Button Event Table in `appFw.so`

### 2.1 Event Name Table Metadata

- **Location in `appFw.so` (PT_LOAD[1], `SEG1_DELTA = 0x10000`, `file_off = va - 0x10000`):**
  - Start VA: `0x05385e08` (`file_off = 0x05375e08`)
  - End VA: `0x053ebb78` (`file_off = 0x053dbb78`)
  - Record layout: `struct { uint32_t id; uint32_t len_with_nul; uint64_t str_va; }` (16 bytes)
  - Total records: **26,071** (of which **445** are `EVENT_INPUT_*`)
- **Verified NOOP / Unassigned Custom Event IDs:**
  - `0x020f00bc` (rec VA `0x0538a588`): `EVENT_FUNC_CUSTOM_NOT_SET_ON`
  - `0x020f00bd` (rec VA `0x0538a598`): `EVENT_FUNC_CUSTOM_NOT_SET_OFF`

### 2.2 Complete Physical Body Button & Dial Event IDs

| Physical Control (A1 II) | `_ON` | `_OFF` | `_REPEAT` | Firmware Name Prefix |
|---|---|---|---|---|
| **Control Wheel Up (DISP)** | `0x02010000` | `0x02010001` | `0x02010002` | `EVENT_INPUT_TACT_UP_*` |
| **Control Wheel Down** | `0x02010003` | `0x02010004` | `0x02010005` | `EVENT_INPUT_TACT_DOWN_*` |
| **Control Wheel Left** | `0x02010006` | `0x02010007` | `0x02010008` | `EVENT_INPUT_TACT_LEFT_*` |
| **Control Wheel Right (ISO)** | `0x02010009` | `0x0201000a` | `0x0201000b` | `EVENT_INPUT_TACT_RIGHT_*` |
| **Control Wheel Center** | `0x0201000c` | `0x0201000d` | `0x0201000e` | `EVENT_INPUT_TACT_ENTER_*` |
| **MENU** | `0x0201000f` | `0x02010010` | `0x020f0008` (long) | `EVENT_INPUT_TACT_MENU_*` |
| **Multi-Selector Up** | `0x02010011` | `0x02010012` | `0x02010013` | `EVENT_INPUT_TACT_MULTI_SELECTOR_UP_*` |
| **Multi-Selector Down** | `0x02010014` | `0x02010015` | `0x02010016` | `EVENT_INPUT_TACT_MULTI_SELECTOR_DOWN_*` |
| **Multi-Selector Left** | `0x02010017` | `0x02010018` | `0x02010019` | `EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_*` |
| **Multi-Selector Right** | `0x0201001a` | `0x0201001b` | `0x0201001c` | `EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_*` |
| **Multi-Selector Press** | `0x0201001d` | `0x0201001e` | `0x0201001f` | `EVENT_INPUT_TACT_MULTI_SELECTOR_ENTER_*` |
| **Multi-Selector Right-Up** | `0x02010020` | `0x02010021` | `0x02010022` | `EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_UP_*` |
| **Multi-Selector Right-Down** | `0x02010023` | `0x02010024` | `0x02010025` | `EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_DOWN_*` |
| **Multi-Selector Left-Up** | `0x02010026` | `0x02010027` | `0x02010028` | `EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_UP_*` |
| **Multi-Selector Left-Down** | `0x02010029` | `0x0201002a` | `0x0201002b` | `EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_DOWN_*` |
| **Fn** | `0x02020000` | `0x02020001` | `0x02020002` | `EVENT_INPUT_TACT_FN_*` |
| **Playback** | `0x02020003` | `0x02020004` | — | `EVENT_INPUT_TACT_PLAY_*` |
| **Trash / Delete (C4)** | `0x02030000` | `0x02030001` | `0x02030002` | `EVENT_INPUT_TACT_DELETE_*` |
| **C1** | `0x02150000` | `0x02150001` | `0x02150002` | `EVENT_INPUT_KEY_TACT_CUSTOM_*` |
| **C2** | `0x02150003` | `0x02150004` | `0x02150005` | `EVENT_INPUT_KEY_TACT_CUSTOM2_*` |
| **C3** | `0x02150006` | `0x02150007` | `0x02150008` | `EVENT_INPUT_KEY_TACT_CUSTOM3_*` |
| **C5 (Front Custom)** | `0x02150009` | `0x0215000a` | `0x0215000b` | `EVENT_INPUT_KEY_TACT_CUSTOM5_*` |
| **C6** | `0x0215000c` | `0x0215000d` | `0x0215000e` | `EVENT_INPUT_KEY_TACT_CUSTOM6_*` |
| **Movie / Rec** | `0x0215000f` | `0x02150010` | `0x02150011` | `EVENT_INPUT_KEY_TACT_STARTSTOP_*` |
| **Lens Focus Hold** | `0x02150013` | `0x02150012` | — | `EVENT_INPUT_KEY_LENS_FH_ON` / `_OFF` |
| **AEL** | `0x02150014` | `0x02150015` | `0x02150016` | `EVENT_INPUT_KEY_TACT_AEL_*` |
| **AF-ON** | `0x02150017` | `0x02150018` | `0x02150019` | `EVENT_INPUT_KEY_TACT_AFON_*` |
| **Enlarge** | `0x0215001a` | `0x0215001b` | `0x0215001c` | `EVENT_INPUT_KEY_TACT_ENLARGE_*` |
| **Lock** | `0x02060000` | `0x02060001` | — | `EVENT_INPUT_TACT_LOCK_*` |
| **CAP (Capture)** | `0x02070000` | `0x020f0007` | — | `EVENT_INPUT_TACT_CAP_ON` / `_OFF` |
| **Control Wheels / Dials** | `0x02050000` / `0x02050001` | `0x02050002` / `0x02050003` | `0x02050004` / `0x02050005` / `0x02050006` / `0x02050007` | `WHEEL` / `WHEEL2` / `WHEEL3` / `WHEEL2_SUB` (`_RIGHT` / `_LEFT`) |
| **Mode / Drive / AF-MF / EV** | `0x02240000` | `0x02240004` | `0x02240005` / `0x02240006` | `MODE_DIAL`, `DIAL_DRIVE_MODE`, `SLIDE_AF_MF_MODE`, `SLI_EV_COMPENSATION` |

**Important Note on Shutter S1 / S2:** There are **no** body-shutter `EVENT_INPUT_*_S1_*` or `EVENT_INPUT_*_S2_*` entries in `appFw.so`'s `EVENT_INPUT_*` table (only Bluetooth/SIRCS/Remote shutter events and `EVENT_FUNC_CUSTOM_S1_AND_S2_BUTTON_ON/OFF` at `0x020f00fa`/`0x020f00fb`). Physical S1/S2 shutter signals are routed via the real-time coprocessor / capture path (not standard UI key events) and would trigger real mechanical/electronic shutter actuation if pressed — **use `AF-ON` (`0x02150017`/`0x02150018`), `C1`/`C2`/`C5`, or `AEL` for Doom Fire/Use/Strafe instead of the shutter button!**

---

## Area 3: SD Card / CFexpress Storage & RAM Disk Access

### 3.1 Critical Finding: PrFILE2 Userspace Filesystem (No Linux `/mnt` or `/nmnt` Mount)

Static analysis of `nflasha7_unpacked/sbin/initrc/fstab`, `nflasha7_unpacked/mnt`, `nflasha7_unpacked/nmnt`, `libInfraMediaMount.so`, `libInfraMediaCommon.so`, `libInfraFsys.so`, and `appFw.so` establishes:
1. During normal camera operation, Slot 1 and Slot 2 (dual SD UHS-II / CFexpress Type A slots, backed by kernel drivers `mmc_drv.ko`, `nvme.ko`, `ms_drv.ko`, `mcmn_drv.ko` exposing `/dev/mmcb*`, `/dev/mmcc*`, `/dev/nvme0n1`, `/dev/nvme1n1`) are **NOT** mounted via Linux `mount(2)` at `/mnt` or `/nmnt`. (The `/mnt` directory is only used by the updater `common.src` and factory/debug tools like `Wltestcmd` and `libJiritsu.so`.)
2. Instead, Sony's camera stack manages FAT32/exFAT cards entirely via **`/usr/lib/libInfraFsys.so`** (eSOL **PrFILE2**), using DOS-style drive prefixes **`A:/`** and **`B:/`** (e.g., `libInfraFsys.so` strings: `"infile, outfile format: /.... (Linux File) or x:..... (PrFile)"`, `"%c:/DCIM/100MSDCF/DSC%05d.JPG"`).
3. **`libInfraFsys.so` is already loaded inside `im.elf`**, and `appFw.so` directly links `Fsys_Open`, `Fsys_Read`, `Fsys_Close`, `Fsys_GetDriveLetter`, `Fsys_FindFirst`, `Fsys_FindNext`, and `Fsys_GetDriveInfo` in its own `.rela.plt`!

### 3.2 Verified Read-Only Card Access API (`libInfraFsys.so`)

Disassembled directly from `libInfraFsys.so` (`0x35e90`, `0x36120`, `0x36c58`, `0x36004`, `0x35884`, `0x35d80`) and `appFw.so` (`0x25a8014` -> `0x332983c` -> `Fsys_Open@plt`):

```c
int32_t  Fsys_Open(const char *path, void **handle_out, uint32_t flags);
    // flags = 0x1 (A1M2_FSYS_OPEN_RDONLY); returns 0 on success, <0 (0x8000xxxx) on error
int32_t  Fsys_Read(void *handle, void *buf, int32_t size);
    // returns >=0 bytes read on success, <0 on error
int32_t  Fsys_Seek(void *handle, int64_t offset, int32_t whence, uint64_t *new_pos_out);
    // whence: 0=SEEK_SET, 1=SEEK_CUR, 2=SEEK_END; new_pos_out may be NULL; returns 0 on success
int32_t  Fsys_Close(void *handle);
    // returns 0 on success
uint32_t Fsys_GetMountDrives(void);
    // returns bitmask of currently mounted PrFILE2 drives
char     Fsys_GetDriveLetter(const char *dev_path);
```

This lets Doom read `A:/DOOM1.WAD` or `B:/DOOM1.WAD` **completely read-only and coherently with Sony's own card manager**, without mounting any block device or risking card corruption!

### 3.3 RAM Disk vs. Flash Temporary Paths

- **`/tmp_wbshd`** — **Verified `tmpfs` RAM disk** (mounted in `/sbin/init2`: `mount -t tmpfs none /tmp_wbshd`). Safe for Doom staging, shared libraries (`libdoom.so`), logs, and temporary files.
- **`/tmp` and `/tmp/jiritsu`** — **eMMC flash (`/dev/nflasha10`, vfat `rw,sync`)** per `/sbin/initrc/fstab`. **Do NOT use `/tmp` as a RAM disk.**

---

## Area 4: `appFw.so` ELF Metadata, Guard Bytes, Hook/Cave, and PLT/GOT

### 4.1 Binary Identity & Segments

- **File:** `/usr/lib/appFw.so` (`94,665,016` bytes / `0x05a47938`)
- **SHA-256:** `d04cc70b41382a147ef5c67d7e86ba706d66526aee17619767b07cbb416b77ca`
- **ELF Type:** `ET_DYN`, `EM_AARCH64`, Entry `0x01561cc0`
- **Program Headers:**
  - `PT_LOAD[0]` (`PF_R | PF_X`): `off=0x0`, `vaddr=0x0`, `filesz=0x4d0d8a5`, `memsz=0x4d0d8a5`, `align=0x10000` (`delta = 0x0`)
  - `PT_LOAD[1]` (`PF_R | PF_W`): `off=0x4d0e780`, `vaddr=0x4d1e780`, `filesz=0xd389c8`, `memsz=0x4610040`, `align=0x10000` (**`SEG1_DELTA = 0x10000`**)
  - `PT_GNU_RELRO`: `off=0x4d0e780`, `vaddr=0x4d1e780`, `filesz=0x9b7880`
- **Zero-Tail Executable Cave (PT_LOAD[0]):**
  - All bytes in `[0x04d0d8a5, 0x04d0e000)` (`1,883` bytes) are verified `0x00` (indeed `[0x04d0d8a5, 0x04d0e780)` is all zero).
  - 16-byte aligned usable cave: **`0x04d0d8b0 .. 0x04d0e000`** (`0x750` = **1,872 bytes**), inside the final r-x 4 KiB page mapped for `PT_LOAD[0]`.

### 4.2 Verified Hook Site & Guard Disassembly

#### `process_input_event` (`appFw.so + 0x01d22164`)
```asm
0x01d22164: ff0312d1  (0xd11203ff)  sub  sp, sp, #0x480
0x01d22168: fd7bbaa9  (0xa9ba7bfd)  stp  x29, x30, [sp, #-0x60]!
0x01d2216c: fd030091  (0x910003fd)  mov  x29, sp
0x01d22170: f35301a9  (0xa90153f3)  stp  x19, x20, [sp, #0x10]
```
- Arguments: `x0 = this`, `x1 = InputEvent *ev` (`sizeof = 0x178`; `*(u32*)(ev+0) == 0` for key events; `*(u32*)(ev+8) == event_id`), `w2 = u8`, `w3 = u8`.
- Epilogue (`0x01d22384..0x01d223a0`): returns `uxtb(w2)`.
- Replacing `*(uint32_t *)(x1 + 8)` with `0x020f00bc` (`EVENT_FUNC_CUSTOM_NOT_SET_ON`) cleanly neutralizes the key press before Sony's dispatcher acts on it.

#### `system_mode` Getter (`appFw.so + 0x0268eb3c`)
```asm
0x0268eb3c: 609402d0  (0xd0029460)  adrp x0, #0x791c000
0x0268eb40: 01a19ad2  (0xd29aa101)  mov  x1, #0xd508
0x0268eb44: 00201291  (0x91122000)  add  x0, x0, #0x488
0x0268eb48: 0000018b  (0x8b010000)  add  x0, x0, x1
0x0268eb4c: c0035fd6  (0xd65f03c0)  ret
```
- Returns `uint32_t *` pointing to `appFw_base + 0x07929990` (in `.bss`; called 614 times across `appFw.so`).

#### Main UI `drawFramebuffer` Callsite (`appFw.so + 0x01683430`)
```asm
0x01683430: 8c6efb97  (0x97fb6e8c)  bl #0x155ee60  ; UXEngine::gfxeng()@plt
0x01683434: 3f76fb97  (0x97fb763f)  bl #0x1560d30  ; ux::gfxeng::GraphicsEngine::drawFramebuffer()@plt
0x01683438: f303002a  (0x2a0003f3)  mov w19, w0
```

### 4.3 Verified `appFw.so` PLT / GOT Table

`.plt` base = `0x0155e710` (32-byte header, 16-byte stubs, 857 `.rela.plt` entries):

| Symbol | `.plt` Offset | `.got.plt` Offset |
|---|---|---|
| `dlopen` | `0x0155fb10` | `0x056d69f0` |
| `dlsym` | `0x0155fe80` | `0x056d6ba8` |
| `dlclose` | `0x01560d60` | `0x056d7318` |
| `mmap` | `0x01560200` | `0x056d6d68` |
| `munmap` | `0x0155f4c0` | `0x056d66c8` |
| `open` | `0x0155ead0` | `0x056d61d0` |
| `close` | `0x01560a90` | `0x056d71b0` |
| `read` | `0x0155ebc0` | `0x056d6248` |
| `write` | `0x0155fbd0` | `0x056d6a50` |
| `usleep` | `0x015600d0` | `0x056d6cd0` |
| `malloc` / `calloc` / `free` | `0x0155ec10` / `0x01560850` / `0x01560e40` | `0x056d6270` / `0x056d7090` / `0x056d7388` |
| `memcpy` / `memset` / `memmove` | `0x0155eaf0` / `0x0155e9b0` / `0x0155e770` | `0x056d61e0` / `0x056d6140` / `0x056d6020` |
| `fopen` / `fread` / `fwrite` / `fseek` / `ftell` / `fclose` | `0x01560fc0` / `0x01560b40` / `0x01561530` / `0x0155fe00` / `0x0155f7e0` / `0x0155fe70` | `0x056d7448` / `0x056d7208` / `0x056d7700` / `0x056d6b68` / `0x056d6858` / `0x056d6ba0` |
| `pthread_mutex_init` / `_lock` / `_unlock` | `0x0155efc0` / `0x01561750` / `0x01561560` | `0x056d6448` / `0x056d7810` / `0x056d7718` |
| `Fsys_Open` / `Fsys_Read` / `Fsys_Close` | `0x0155fa70` / `0x0155f370` / `0x01561050` | — |
| `GRM_screenGetOnBitmap` / `GRM_fbrmLockSwap` / `GRM_fbrmUnlockSwap` | `0x01560820` / `0x01561a40` / `0x01561c30` | `0x056d7078` / `0x056d7988` / `0x056d7a80` |

**Not in `appFw.so`'s `.rela.plt` / `.rela.dyn`:** `pthread_create`, `pthread_join`, `pthread_detach`, `dlerror`, `ioctl`, `clock_gettime`, `nanosleep`, `gettimeofday`, `mprotect`, `lseek`, `opendir`/`readdir`/`closedir`. Because `libpthread.so.0`, `libdl.so.2`, `librt.so.1`, and `libc.so.6` are all `DT_NEEDED` of both `im.elf` and `appFw.so`, all of these are immediately resolvable at runtime via `dlsym(NULL, "<name>")` using `appFw.so + 0x0155fe80` (`dlsym@plt`), or directly by a `dlopen()`-loaded `libdoom.so`!

---

## Verified Firmware Facts vs. Hypotheses Requiring Runtime Recon on Hardware

### Verified Static Firmware Facts
- `appFw.so` SHA-256, `PT_LOAD` layout, `SEG1_DELTA = 0x10000`, `0x1d22164` guard bytes, `0x4d0d8b0..0x4d0e000` zero cave, `0x268eb3c`, all PLT/GOT offsets, and all 445 `EVENT_INPUT_*` IDs.
- `libObj.so` SHA-256, all 29 exported `GRM_*` symbols + internal FBRM offsets (`0x0f5174`, `0x0f5208`, `0x0f5230`, `0x0f52e8`), `640×480` OSD initialization (`0x15d584..0x15d590`), exact pixel channel layouts for format `1` (16-bit RGBA4444 u16) and format `2` (32-bit ABGR8888 / u32 `0xRRGGBBAA`), and `/dev/mem` `O_RDWR | O_SYNC` (`0x101002`) uncached mapping.
- `/tmp_wbshd` is `tmpfs`; `/tmp` is flash (`/dev/nflasha10`); SD/CFexpress cards use `libInfraFsys.so` PrFILE2 (`Fsys_Open(..., 1)` / `Fsys_Read` / `Fsys_Seek` / `Fsys_Close`).

### Hypotheses Requiring Runtime Recon on Physical A1 II Hardware
1. **Active OSD Pixel Format in Live View / Playback:** `GRM_fbrmSetScreenPreference` is called with both `1` (16-bit) and `2` (32-bit) in different `appFw.so` states. Recon should log `GRM_bitmapGetFormat`, `GRM_bitmapGetRectangle`, `GRM_bitmapGetRowPixelCount`, and `GRM_bitmapGetSize` in the target launch mode. (Doom renderer should support both formats dynamically.)
2. **Direct Front-Buffer Scanout vs. `GRM_fbrmSwap`:** Whether writing to `onBitmap` in place appears immediately on the LCD without calling `GRM_fbrmSwap` (`0x0f5230`), OR whether the video/OSD coprocessor requires the `MpOsdTransSetMpOsdData` UIPC notification from `GRM_fbrmSwap`, must be tested on real hardware.
3. **Live-View Background Alpha / UI Thread Contention:** Writing `alpha = 0xFF` to the 640×480 OSD plane should occlude the live-view camera sensor feed underneath; recon should confirm whether `alpha = 0xFF` is fully opaque and whether gating `appFw.so + 0x01683434` (`drawFramebuffer`) cleanly pauses Sony's UI without watchdog or UIPC stalls.
4. **PrFILE2 Drive Letter Mapping (`A:/` vs `B:/`):** Recon should call `Fsys_GetMountDrives()` and test `Fsys_Open("A:/DOOM1.WAD", &h, 1)` / `Fsys_Open("B:/DOOM1.WAD", &h, 1)` with a card in Slot 1 vs. Slot 2 to confirm exact slot-to-letter mapping and check `Fsys_Read` throughput.
5. **Physical Button Mapping Verification:** Recon should log `*(u32*)(ev + 8)` inside `process_input_event` while pressing C1, C2, C3, C4 (Trash), C5, AF-ON, AEL, Movie/Rec, Menu, Fn, Playback, D-pad, Multi-Selector, and Dials to confirm 1:1 physical mapping and confirm that `CAP_ON` (`0x02070000`) is not triggered unintentionally.
6. **`/tmp_wbshd` Free Capacity:** Verify available `tmpfs` space on `/tmp_wbshd` (`statvfs` / `df`) to confirm whether `DOOM1.WAD` (~4.2 MB) and `libdoom.so` can reside in RAM or if the WAD should be streamed directly via `Fsys_Open`/`Fsys_Read` from Slot 1/2.
