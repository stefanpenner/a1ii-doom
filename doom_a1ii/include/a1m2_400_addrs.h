/*
 * a1m2_400_addrs.h — Verified Reverse-Engineering Constants for Sony A1 II (ILCE-1M2) Firmware 4.00
 *
 * Extracted and verified statically from:
 *   /usr/lib/appFw.so         (SHA-256: d04cc70b41382a147ef5c67d7e86ba706d66526aee17619767b07cbb416b77ca)
 *   /usr/lib/libObj.so        (SHA-256: 9e5dd2479083304ff4d7c82072bea39e890e37640381d8d312cf1766a4bb3b7e)
 *   /usr/lib/libInfraFsys.so  (PrFILE2 FAT/exFAT userspace filesystem library)
 *   /usr/bin/im.elf           (PT_INTERP: /lib/ld-linux-aarch64.so.1, glibc 2.25)
 *
 * Compatible with both hosted and freestanding C11 builds.
 */

#pragma once
#ifndef A1M2_400_ADDRS_H
#define A1M2_400_ADDRS_H

#if defined(__STDC_HOSTED__) && __STDC_HOSTED__ == 1
#include <stddef.h>
#include <stdint.h>
#else
#if !defined(_STDINT_H) && !defined(__stdint_h) && !defined(_GCC_STDINT_H)
typedef signed char        int8_t;
typedef short              int16_t;
typedef int                int32_t;
typedef long               int64_t;
typedef unsigned char      uint8_t;
typedef unsigned short     uint16_t;
typedef unsigned int       uint32_t;
typedef unsigned long      uint64_t;
typedef unsigned long      uintptr_t;
typedef unsigned long      size_t;
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 1. Target Firmware & Runtime Environment Metadata
 * ============================================================================ */

#define A1M2_MODEL_NAME                 "ILCE-1M2"
#define A1M2_FW_VERSION                 "4.00"
#define A1M2_KERNEL_VERMAGIC            "4.9.337-scel SMP preempt mod_unload aarch64"
#define A1M2_GLIBC_VERSION              "2.25"
#define A1M2_DYNAMIC_LINKER_PATH        "/lib/ld-linux-aarch64.so.1"

#define A1M2_APPFW_PATH                 "/usr/lib/appFw.so"
#define A1M2_APPFW_SIZE                 0x05a47938UL
#define A1M2_APPFW_SHA256               "d04cc70b41382a147ef5c67d7e86ba706d66526aee17619767b07cbb416b77ca"

#define A1M2_LIBOBJ_PATH                "/usr/lib/libObj.so"
#define A1M2_LIBOBJ_SIZE                0x002c2500UL
#define A1M2_LIBOBJ_SHA256              "9e5dd2479083304ff4d7c82072bea39e890e37640381d8d312cf1766a4bb3b7e"

#define A1M2_LIBINFRAFSYS_PATH          "/usr/lib/libInfraFsys.so"
#define A1M2_IM_ELF_PATH                "/usr/bin/im.elf"

/* ============================================================================
 * 2. appFw.so ELF Segments, Hook Sites, Guard Words, and Cave
 * ============================================================================ */

/* PT_LOAD[0] (r-x): file_off == vaddr (delta = 0) */
#define A1M2_APPFW_SEG0_OFF             0x00000000UL
#define A1M2_APPFW_SEG0_VADDR           0x00000000UL
#define A1M2_APPFW_SEG0_FILESZ          0x04d0d8a5UL
#define A1M2_APPFW_SEG0_MEMSZ           0x04d0d8a5UL

/* PT_LOAD[1] (rw-): vaddr - file_off == 0x10000 */
#define A1M2_APPFW_SEG1_OFF             0x04d0e780UL
#define A1M2_APPFW_SEG1_VADDR           0x04d1e780UL
#define A1M2_APPFW_SEG1_FILESZ          0x00d389c8UL
#define A1M2_APPFW_SEG1_MEMSZ           0x04610040UL
#define A1M2_APPFW_SEG1_DELTA           0x00010000UL

/* Zero-tail executable cave at end of PT_LOAD[0] (all bytes verified 0x00 in [0x4d0d8a5, 0x4d0e000)) */
#define A1M2_APPFW_CAVE_RAW_START       0x04d0d8a5UL
#define A1M2_APPFW_CAVE_START           0x04d0d8b0UL  /* 16-byte aligned */
#define A1M2_APPFW_CAVE_END             0x04d0e000UL  /* 4 KiB page boundary */
#define A1M2_APPFW_CAVE_SIZE            0x00000750UL  /* 1872 bytes */

/*
 * Hook site: process_input_event(void *this_x0, InputEvent *ev_x1, uint8_t flag2_w2, uint8_t flag3_w3)
 *   ev->type     = *(uint32_t *)((uint8_t *)ev + 0x00)   (0 == key/button event)
 *   ev->event_id = *(uint32_t *)((uint8_t *)ev + 0x08)   (EVENT_INPUT_* ID)
 *   sizeof(*ev)  = 0x178
 *   returns w2 (uxtb)
 */
#define A1M2_APPFW_PROCESS_INPUT_EVENT  0x01d22164UL
#define A1M2_APPFW_PIE_EV_TYPE_OFF      0x00U
#define A1M2_APPFW_PIE_EV_ID_OFF        0x08U
#define A1M2_APPFW_PIE_EV_SIZE          0x178U

/* Exact AArch64 instruction guard words at 0x01d22164 */
#define A1M2_GUARD_PIE_0                0xd11203ffU   /* sub  sp, sp, #0x480          */
#define A1M2_GUARD_PIE_1                0xa9ba7bfdU   /* stp  x29, x30, [sp, #-0x60]! */
#define A1M2_GUARD_PIE_2                0x910003fdU   /* mov  x29, sp                 */
#define A1M2_GUARD_PIE_3                0xa90153f3U   /* stp  x19, x20, [sp, #0x10]   */

/*
 * Main UI drawFramebuffer callsite in appFw.so:
 *   0x01683430: bl UXEngine::gfxeng()@plt                    (0x155ee60)
 *   0x01683434: bl ux::gfxeng::GraphicsEngine::drawFramebuffer()@plt (0x1560d30)
 *   0x01683438: mov w19, w0
 */
#define A1M2_APPFW_UI_DRAW_CALLSITE     0x01683430UL
#define A1M2_APPFW_UI_DRAW_BL           0x01683434UL
#define A1M2_GUARD_UI_DRAW_0            0x97fb6e8cU   /* bl #0x155ee60 */
#define A1M2_GUARD_UI_DRAW_1            0x97fb763fU   /* bl #0x1560d30 */
#define A1M2_GUARD_UI_DRAW_2            0x2a0003f3U   /* mov w19, w0   */

/*
 * system_mode getter in appFw.so: returns uint32_t* pointing to appFw_base + 0x07929990
 *   0x0268eb3c: adrp x0, #0x791c000
 *   0x0268eb40: mov  x1, #0xd508
 *   0x0268eb44: add  x0, x0, #0x488
 *   0x0268eb48: add  x0, x0, x1
 *   0x0268eb4c: ret
 */
#define A1M2_APPFW_SYSTEM_MODE_FN       0x0268eb3cUL
#define A1M2_APPFW_SYSTEM_MODE_BSS_VA   0x07929990UL
#define A1M2_GUARD_SYSMODE_0            0xd0029460U
#define A1M2_GUARD_SYSMODE_1            0xd29aa101U
#define A1M2_GUARD_SYSMODE_2            0x91122000U
#define A1M2_GUARD_SYSMODE_3            0x8b010000U
#define A1M2_GUARD_SYSMODE_4            0xd65f03c0U

/* ============================================================================
 * 3. appFw.so Verified PLT & GOT Offsets (relative to appFw.so base)
 * ============================================================================ */

/* Dynamic loader */
#define A1M2_APPFW_PLT_DLOPEN           0x0155fb10UL
#define A1M2_APPFW_GOT_DLOPEN           0x056d69f0UL
#define A1M2_APPFW_PLT_DLSYM            0x0155fe80UL
#define A1M2_APPFW_GOT_DLSYM            0x056d6ba8UL
#define A1M2_APPFW_PLT_DLCLOSE          0x01560d60UL
#define A1M2_APPFW_GOT_DLCLOSE          0x056d7318UL

/* Memory & low-level POSIX I/O */
#define A1M2_APPFW_PLT_MEMMOVE          0x0155e770UL
#define A1M2_APPFW_PLT_MEMSET           0x0155e9b0UL
#define A1M2_APPFW_PLT_OPEN             0x0155ead0UL
#define A1M2_APPFW_GOT_OPEN             0x056d61d0UL
#define A1M2_APPFW_PLT_MEMCPY           0x0155eaf0UL
#define A1M2_APPFW_PLT_READ             0x0155ebc0UL
#define A1M2_APPFW_PLT_MALLOC           0x0155ec10UL
#define A1M2_APPFW_PLT_PTHREAD_MTX_INIT 0x0155efc0UL
#define A1M2_APPFW_PLT_FPRINTF          0x0155f0a0UL
#define A1M2_APPFW_PLT_VSNPRINTF        0x0155f180UL
#define A1M2_APPFW_PLT_MUNMAP           0x0155f4c0UL
#define A1M2_APPFW_PLT_SNPRINTF         0x0155f580UL
#define A1M2_APPFW_PLT_FTELL            0x0155f7e0UL
#define A1M2_APPFW_PLT_PRINTF           0x0155f8d0UL
#define A1M2_APPFW_PLT_WRITE            0x0155fbd0UL
#define A1M2_APPFW_PLT_FSEEK            0x0155fe00UL
#define A1M2_APPFW_PLT_FCLOSE           0x0155fe70UL
#define A1M2_APPFW_PLT_USLEEP           0x015600d0UL
#define A1M2_APPFW_PLT_MMAP             0x01560200UL
#define A1M2_APPFW_GOT_MMAP             0x056d6d68UL
#define A1M2_APPFW_PLT_CALLOC           0x01560850UL
#define A1M2_APPFW_PLT_CLOSE            0x01560a90UL
#define A1M2_APPFW_PLT_FREAD            0x01560b40UL
#define A1M2_APPFW_PLT_FSYNC            0x01560c30UL
#define A1M2_APPFW_PLT_FREE             0x01560e40UL
#define A1M2_APPFW_PLT_FOPEN            0x01560fc0UL
#define A1M2_APPFW_PLT_FWRITE           0x01561530UL
#define A1M2_APPFW_PLT_PTHREAD_MTX_UNLK 0x01561560UL
#define A1M2_APPFW_PLT_PTHREAD_MTX_LOCK 0x01561750UL
#define A1M2_APPFW_PLT_XSTAT            0x01561850UL

/* Note: pthread_create, dlerror, ioctl, clock_gettime, nanosleep, mprotect are NOT in
 * appFw.so .rela.plt — resolve them via dlsym(RTLD_DEFAULT / NULL, "<name>") using PLT_DLSYM. */

/* GRM / UXEngine PLT entries in appFw.so */
#define A1M2_APPFW_PLT_UXENGINE_GFXENG          0x0155ee60UL
#define A1M2_APPFW_PLT_GRM_SET_SCREEN_PREF      0x0155f260UL
#define A1M2_APPFW_PLT_GRM_BMP_GET_SIZE         0x0155f4e0UL
#define A1M2_APPFW_PLT_GRM_BMP_GET_RECT         0x0155fc20UL
#define A1M2_APPFW_PLT_GRM_BMP_GET_FORMAT       0x01560310UL
#define A1M2_APPFW_PLT_GRM_SCREEN_IS_DIRTY      0x01560550UL
#define A1M2_APPFW_PLT_GRM_SCREEN_GET_ON_BMP    0x01560820UL
#define A1M2_APPFW_PLT_GRM_BMP_READ_UNLOCK      0x015608d0UL
#define A1M2_APPFW_PLT_GRM_REG_DRAW_COMP_CB     0x01560c50UL
#define A1M2_APPFW_PLT_GFXENG_DRAW_FB           0x01560d30UL
#define A1M2_APPFW_PLT_GRM_BMP_READ_LOCK        0x01561360UL
#define A1M2_APPFW_PLT_GRM_FBRM_LOCK_SWAP       0x01561a40UL
#define A1M2_APPFW_PLT_GRM_FBRM_UNLOCK_SWAP     0x01561c30UL

/* PrFILE2 (libInfraFsys.so) PLT entries in appFw.so */
#define A1M2_APPFW_PLT_FSYS_FIND_FIRST          0x0155ed10UL
#define A1M2_APPFW_PLT_FSYS_GET_DRIVE_LETTER    0x0155ed60UL
#define A1M2_APPFW_PLT_FSYS_READ                0x0155f370UL
#define A1M2_APPFW_PLT_FSYS_OPEN                0x0155fa70UL
#define A1M2_APPFW_PLT_FSYS_GET_DRIVE_INFO      0x0155fc70UL
#define A1M2_APPFW_PLT_FSYS_FIND_NEXT           0x01560bb0UL
#define A1M2_APPFW_PLT_FSYS_CLOSE               0x01561050UL

/* ============================================================================
 * 4. Display / OSD Rendering Architecture (libObj.so — GRM / FBRM / UXEngine)
 * ============================================================================ */

/* Physical rear LCD panel vs. GRM OSD plane dimensions */
#define A1M2_LCD_PHYS_WIDTH             1024U
#define A1M2_LCD_PHYS_HEIGHT            682U
#define A1M2_OSD_WIDTH                  640U   /* Verified at libObj.so 0x15d588: mov w1, #0x280 */
#define A1M2_OSD_HEIGHT                 480U   /* Verified at libObj.so 0x15d584: mov w2, #0x1e0 */

/* libObj.so PT_LOAD metadata */
#define A1M2_LIBOBJ_SEG0_FILESZ         0x002442e1UL
#define A1M2_LIBOBJ_SEG1_DELTA          0x00010000UL

/* Exported GRM/BMP/UXEngine symbols in libObj.so (resolvable via dlsym(NULL, name)) */
#define A1M2_SYM_GRM_SCREEN_GET_ON_BMP      "GRM_screenGetOnBitmap"
#define A1M2_SYM_GRM_SCREEN_IS_DIRTY        "GRM_screenIsDirty"
#define A1M2_SYM_GRM_FBRM_SET_SCREEN_PREF   "GRM_fbrmSetScreenPreference"
#define A1M2_SYM_GRM_FBRM_LOCK_SWAP         "GRM_fbrmLockSwap"
#define A1M2_SYM_GRM_FBRM_UNLOCK_SWAP       "GRM_fbrmUnlockSwap"
#define A1M2_SYM_GRM_FBRM_REG_DRAW_COMP_CB  "GRM_fbrmRegisterDrawCompletionCb"
#define A1M2_SYM_GRM_BMP_GET_RECT           "GRM_bitmapGetRectangle"
#define A1M2_SYM_GRM_BMP_GET_SIZE           "GRM_bitmapGetSize"
#define A1M2_SYM_GRM_BMP_GET_FORMAT         "GRM_bitmapGetFormat"
#define A1M2_SYM_GRM_BMP_GET_PHYS           "GRM_bitmapGetPhysicalAddress"
#define A1M2_SYM_GRM_BMP_GET_ROW_PIXELS     "GRM_bitmapGetRowPixelCount"
#define A1M2_SYM_GRM_BMP_READ_LOCK          "GRM_bitmapReadLockBits"
#define A1M2_SYM_GRM_BMP_READ_UNLOCK        "GRM_bitmapReadUnlockBits"
#define A1M2_SYM_GRM_BMP_WRITE_LOCK         "GRM_bitmapWriteLockBits"
#define A1M2_SYM_GRM_BMP_WRITE_UNLOCK       "GRM_bitmapWriteUnlockBits"
#define A1M2_SYM_GRM_GPERM_FILLRECT         "GRM_gpermFillrect"
#define A1M2_SYM_GRM_GPERM_RECTBLIT         "GRM_gpermRectblit"
#define A1M2_SYM_GFXENG_GET_INSTANCE        "_ZN2ux6gfxeng14GraphicsEngine15sys_getInstanceEv"
#define A1M2_SYM_GFXENG_GET_FB_WIDTH        "_ZNK2ux6gfxeng14GraphicsEngine19getFramebufferWidthEv"
#define A1M2_SYM_GFXENG_GET_FB_HEIGHT       "_ZNK2ux6gfxeng14GraphicsEngine20getFramebufferHeightEv"
#define A1M2_SYM_GFXENG_DRAW_FB             "_ZN2ux6gfxeng14GraphicsEngine15drawFramebufferEv"

/* Exact offsets inside libObj.so (compute libObj_base = (uintptr_t)dlsym(NULL, "GRM_screenGetOnBitmap") - 0x000f5314) */
#define A1M2_LIBOBJ_OFF_GRM_SET_SCREEN_PREF     0x000f5090UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_PREPARE_RENDERING   0x000f5174UL  /* internal: int32_t (void) */
#define A1M2_LIBOBJ_OFF_GRM_WAIT_READY          0x000f51c8UL  /* internal: int32_t (void) */
#define A1M2_LIBOBJ_OFF_GRM_PREPARE_SWAP        0x000f5208UL  /* internal: int32_t (void) */
#define A1M2_LIBOBJ_OFF_GRM_SWAP                0x000f5230UL  /* internal: int32_t (0, 0, 0, const BMP_RectangleRecord *dirty) */
#define A1M2_LIBOBJ_OFF_GRM_CANCEL_SWAP         0x000f5270UL  /* internal: int32_t (void) */
#define A1M2_LIBOBJ_OFF_GRM_SCREEN_IS_DIRTY     0x000f52b0UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_OFF_BMP  0x000f52e8UL  /* internal: int32_t (void **bmp_out) */
#define A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_ON_BMP   0x000f5314UL  /* exported: int32_t (void **bmp_out) */
#define A1M2_LIBOBJ_OFF_GRM_LOCK_SWAP           0x000f53b8UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_UNLOCK_SWAP         0x000f53d4UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_REG_DRAW_COMP_CB    0x000f541cUL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_GET_RECT        0x000fd018UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_GET_SIZE        0x000fd0bcUL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_GET_FORMAT      0x000fd0d0UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_GET_PHYS        0x000fd130UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_READ_LOCK       0x000fd158UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_READ_UNLOCK     0x000fd16cUL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_WRITE_LOCK      0x000fd180UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_WRITE_UNLOCK    0x000fd194UL  /* exported */
#define A1M2_LIBOBJ_OFF_GRM_BMP_GET_ROW_PIXELS  0x000fd32cUL  /* exported */

/* Guard words in libObj.so to verify binary identity before calling internal FBRM offsets */
#define A1M2_GUARD_LIBOBJ_GET_ON_BMP_0          0xa9be7bfdU
#define A1M2_GUARD_LIBOBJ_GET_ON_BMP_1          0x910003fdU
#define A1M2_GUARD_LIBOBJ_GET_OFF_BMP_0         0xa9be7bfdU
#define A1M2_GUARD_LIBOBJ_PREPARE_RENDER_0      0xa9bf7bfdU
#define A1M2_GUARD_LIBOBJ_PREPARE_RENDER_1      0x528000e0U
#define A1M2_GUARD_LIBOBJ_PREPARE_SWAP_0        0xa9bf7bfdU
#define A1M2_GUARD_LIBOBJ_PREPARE_SWAP_1        0x52800160U
#define A1M2_GUARD_LIBOBJ_SWAP_0                0xa9be7bfdU
#define A1M2_GUARD_LIBOBJ_SWAP_1                0x528001c0U

/*
 * GRM BMP_PixelFormat values verified from libObj.so 0x1e1d78 & appFw.so 0x30db730 (swap_abgr_to_rgba):
 *   Format 1 (2 BPP): 16-bit RGBA4444 in LE uint16_t: (R4 << 12) | (G4 << 8) | (B4 << 4) | A4
 *                     (memory bytes: [B4<<4 | A4, R4<<4 | G4])
 *   Format 2 (4 BPP): 32-bit RGBA8888 in LE uint32_t: (R8 << 24) | (G8 << 16) | (B8 << 8) | A8
 *                     (memory bytes: [A8, B8, G8, R8] == ABGR8888 byte order)
 *
 * GRM_bitmapWriteLockBits(bmp, A1M2_GRM_LOCK_WAIT_FOREVER, &ptr) returns a CPU virtual address
 * backed by /dev/mem opened with O_RDWR | O_SYNC (0x101002 -> non-cached/write-combining).
 */
#define A1M2_GRM_FMT_ABGR4444_16        1U    /* 2 bytes/pixel, LE u16 0xRGBA */
#define A1M2_GRM_FMT_ABGR8888_32        2U    /* 4 bytes/pixel, LE u32 0xRRGGBBAA (bytes [A,B,G,R]) */
#define A1M2_GRM_LOCK_WAIT_FOREVER      (-1)
#define A1M2_GRM_LOCK_TRYLOCK           0

typedef struct a1m2_bmp_rect {
    int16_t left;
    int16_t top;
    int16_t width;
    int16_t height;
} a1m2_bmp_rect_t;

static inline uint16_t a1m2_pack_fmt1_rgba4444(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (uint16_t)((((uint16_t)(r >> 4)) << 12) |
                      (((uint16_t)(g >> 4)) << 8)  |
                      (((uint16_t)(b >> 4)) << 4)  |
                       ((uint16_t)(a >> 4)));
}

static inline uint32_t a1m2_pack_fmt2_abgr8888(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (((uint32_t)r) << 24) |
           (((uint32_t)g) << 16) |
           (((uint32_t)b) << 8)  |
            ((uint32_t)a);
}

/* ============================================================================
 * 5. Complete Hardware Button Event Table (appFw.so VA 0x05385e08..0x053ebb78)
 * ============================================================================ */

/* Event-name table metadata in appFw.so segment 1 (file_off = va - 0x10000) */
#define A1M2_APPFW_EVTABLE_VA_START     0x05385e08UL
#define A1M2_APPFW_EVTABLE_VA_END       0x053ebb78UL
#define A1M2_APPFW_EVTABLE_COUNT        26071U

/* Swallowed / NOOP event IDs */
#define A1M2_EVT_NOOP_ON                0x020f00bcU   /* EVENT_FUNC_CUSTOM_NOT_SET_ON  */
#define A1M2_EVT_NOOP_OFF               0x020f00bdU   /* EVENT_FUNC_CUSTOM_NOT_SET_OFF */

/* Control Wheel D-Pad (Note: Up=DISP, Right=ISO on A1 II body) */
#define A1M2_EVT_UP_ON                  0x02010000U   /* EVENT_INPUT_TACT_UP_ON     */
#define A1M2_EVT_UP_OFF                 0x02010001U   /* EVENT_INPUT_TACT_UP_OFF    */
#define A1M2_EVT_UP_REPEAT              0x02010002U   /* EVENT_INPUT_TACT_UP_REPEAT */
#define A1M2_EVT_DOWN_ON                0x02010003U   /* EVENT_INPUT_TACT_DOWN_ON     */
#define A1M2_EVT_DOWN_OFF               0x02010004U   /* EVENT_INPUT_TACT_DOWN_OFF    */
#define A1M2_EVT_DOWN_REPEAT            0x02010005U   /* EVENT_INPUT_TACT_DOWN_REPEAT */
#define A1M2_EVT_LEFT_ON                0x02010006U   /* EVENT_INPUT_TACT_LEFT_ON     */
#define A1M2_EVT_LEFT_OFF               0x02010007U   /* EVENT_INPUT_TACT_LEFT_OFF    */
#define A1M2_EVT_LEFT_REPEAT            0x02010008U   /* EVENT_INPUT_TACT_LEFT_REPEAT */
#define A1M2_EVT_RIGHT_ON               0x02010009U   /* EVENT_INPUT_TACT_RIGHT_ON     */
#define A1M2_EVT_RIGHT_OFF              0x0201000aU   /* EVENT_INPUT_TACT_RIGHT_OFF    */
#define A1M2_EVT_RIGHT_REPEAT           0x0201000bU   /* EVENT_INPUT_TACT_RIGHT_REPEAT */
#define A1M2_EVT_CENTER_ON              0x0201000cU   /* EVENT_INPUT_TACT_ENTER_ON     */
#define A1M2_EVT_CENTER_OFF             0x0201000dU   /* EVENT_INPUT_TACT_ENTER_OFF    */
#define A1M2_EVT_CENTER_REPEAT          0x0201000eU   /* EVENT_INPUT_TACT_ENTER_REPEAT */

/* Menu Button */
#define A1M2_EVT_MENU_ON                0x0201000fU   /* EVENT_INPUT_TACT_MENU_ON         */
#define A1M2_EVT_MENU_OFF               0x02010010U   /* EVENT_INPUT_TACT_MENU_OFF        */
#define A1M2_EVT_MENU_LONG_PRESS        0x020f0008U   /* EVENT_INPUT_TACT_MENU_LONG_PRESS */

/* Multi-Selector 8-Way Joystick + Center Press */
#define A1M2_EVT_JOY_UP_ON              0x02010011U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_UP_ON     */
#define A1M2_EVT_JOY_UP_OFF             0x02010012U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_UP_OFF    */
#define A1M2_EVT_JOY_UP_REPEAT          0x02010013U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_UP_REPEAT */
#define A1M2_EVT_JOY_DOWN_ON            0x02010014U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_DOWN_ON     */
#define A1M2_EVT_JOY_DOWN_OFF           0x02010015U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_DOWN_OFF    */
#define A1M2_EVT_JOY_DOWN_REPEAT        0x02010016U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_DOWN_REPEAT */
#define A1M2_EVT_JOY_LEFT_ON            0x02010017U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_ON     */
#define A1M2_EVT_JOY_LEFT_OFF           0x02010018U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_OFF    */
#define A1M2_EVT_JOY_LEFT_REPEAT        0x02010019U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_REPEAT */
#define A1M2_EVT_JOY_RIGHT_ON           0x0201001aU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_ON     */
#define A1M2_EVT_JOY_RIGHT_OFF          0x0201001bU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_OFF    */
#define A1M2_EVT_JOY_RIGHT_REPEAT       0x0201001cU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_REPEAT */
#define A1M2_EVT_JOY_ENTER_ON           0x0201001dU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_ENTER_ON     */
#define A1M2_EVT_JOY_ENTER_OFF          0x0201001eU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_ENTER_OFF    */
#define A1M2_EVT_JOY_ENTER_REPEAT       0x0201001fU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_ENTER_REPEAT */
#define A1M2_EVT_JOY_RIGHT_UP_ON        0x02010020U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_UP_ON     */
#define A1M2_EVT_JOY_RIGHT_UP_OFF       0x02010021U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_UP_OFF    */
#define A1M2_EVT_JOY_RIGHT_UP_REPEAT    0x02010022U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_UP_REPEAT */
#define A1M2_EVT_JOY_RIGHT_DOWN_ON      0x02010023U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_DOWN_ON     */
#define A1M2_EVT_JOY_RIGHT_DOWN_OFF     0x02010024U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_DOWN_OFF    */
#define A1M2_EVT_JOY_RIGHT_DOWN_REPEAT  0x02010025U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_RIGHT_DOWN_REPEAT */
#define A1M2_EVT_JOY_LEFT_UP_ON         0x02010026U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_UP_ON     */
#define A1M2_EVT_JOY_LEFT_UP_OFF        0x02010027U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_UP_OFF    */
#define A1M2_EVT_JOY_LEFT_UP_REPEAT     0x02010028U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_UP_REPEAT */
#define A1M2_EVT_JOY_LEFT_DOWN_ON       0x02010029U   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_DOWN_ON     */
#define A1M2_EVT_JOY_LEFT_DOWN_OFF      0x0201002aU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_DOWN_OFF    */
#define A1M2_EVT_JOY_LEFT_DOWN_REPEAT   0x0201002bU   /* EVENT_INPUT_TACT_MULTI_SELECTOR_LEFT_DOWN_REPEAT */

/* Fn, Playback, Delete/Trash (C4 on A1 II body) */
#define A1M2_EVT_FN_ON                  0x02020000U   /* EVENT_INPUT_TACT_FN_ON         */
#define A1M2_EVT_FN_OFF                 0x02020001U   /* EVENT_INPUT_TACT_FN_OFF        */
#define A1M2_EVT_FN_REPEAT              0x02020002U   /* EVENT_INPUT_TACT_FN_REPEAT     */
#define A1M2_EVT_PLAY_ON                0x02020003U   /* EVENT_INPUT_TACT_PLAY_ON       */
#define A1M2_EVT_PLAY_OFF               0x02020004U   /* EVENT_INPUT_TACT_PLAY_OFF      */
#define A1M2_EVT_DELETE_ON              0x02030000U   /* EVENT_INPUT_TACT_DELETE_ON     (C4 / Trash) */
#define A1M2_EVT_DELETE_OFF             0x02030001U   /* EVENT_INPUT_TACT_DELETE_OFF    (C4 / Trash) */
#define A1M2_EVT_DELETE_REPEAT          0x02030002U   /* EVENT_INPUT_TACT_DELETE_REPEAT (C4 / Trash) */

/* Custom Keys (C1, C2, C3, C5, C6), Movie/Rec (Start/Stop), AEL, AF-ON, Enlarge, Lens FH */
#define A1M2_EVT_C1_ON                  0x02150000U   /* EVENT_INPUT_KEY_TACT_CUSTOM_ON      */
#define A1M2_EVT_C1_OFF                 0x02150001U   /* EVENT_INPUT_KEY_TACT_CUSTOM_OFF     */
#define A1M2_EVT_C1_REPEAT              0x02150002U   /* EVENT_INPUT_KEY_TACT_CUSTOM_REPEAT  */
#define A1M2_EVT_C2_ON                  0x02150003U   /* EVENT_INPUT_KEY_TACT_CUSTOM2_ON     */
#define A1M2_EVT_C2_OFF                 0x02150004U   /* EVENT_INPUT_KEY_TACT_CUSTOM2_OFF    */
#define A1M2_EVT_C2_REPEAT              0x02150005U   /* EVENT_INPUT_KEY_TACT_CUSTOM2_REPEAT */
#define A1M2_EVT_C3_ON                  0x02150006U   /* EVENT_INPUT_KEY_TACT_CUSTOM3_ON     */
#define A1M2_EVT_C3_OFF                 0x02150007U   /* EVENT_INPUT_KEY_TACT_CUSTOM3_OFF    */
#define A1M2_EVT_C3_REPEAT              0x02150008U   /* EVENT_INPUT_KEY_TACT_CUSTOM3_REPEAT */
#define A1M2_EVT_C5_ON                  0x02150009U   /* EVENT_INPUT_KEY_TACT_CUSTOM5_ON  (front button) */
#define A1M2_EVT_C5_OFF                 0x0215000aU   /* EVENT_INPUT_KEY_TACT_CUSTOM5_OFF (front button) */
#define A1M2_EVT_C5_REPEAT              0x0215000bU   /* EVENT_INPUT_KEY_TACT_CUSTOM5_REPEAT */
#define A1M2_EVT_C6_ON                  0x0215000cU   /* EVENT_INPUT_KEY_TACT_CUSTOM6_ON     */
#define A1M2_EVT_C6_OFF                 0x0215000dU   /* EVENT_INPUT_KEY_TACT_CUSTOM6_OFF    */
#define A1M2_EVT_C6_REPEAT              0x0215000eU   /* EVENT_INPUT_KEY_TACT_CUSTOM6_REPEAT */
#define A1M2_EVT_MOVIE_REC_ON           0x0215000fU   /* EVENT_INPUT_KEY_TACT_STARTSTOP_ON     */
#define A1M2_EVT_MOVIE_REC_OFF          0x02150010U   /* EVENT_INPUT_KEY_TACT_STARTSTOP_OFF    */
#define A1M2_EVT_MOVIE_REC_REPEAT       0x02150011U   /* EVENT_INPUT_KEY_TACT_STARTSTOP_REPEAT */
#define A1M2_EVT_LENS_FH_OFF            0x02150012U   /* EVENT_INPUT_KEY_LENS_FH_OFF */
#define A1M2_EVT_LENS_FH_ON             0x02150013U   /* EVENT_INPUT_KEY_LENS_FH_ON  */
#define A1M2_EVT_AEL_ON                 0x02150014U   /* EVENT_INPUT_KEY_TACT_AEL_ON     */
#define A1M2_EVT_AEL_OFF                0x02150015U   /* EVENT_INPUT_KEY_TACT_AEL_OFF    */
#define A1M2_EVT_AEL_REPEAT             0x02150016U   /* EVENT_INPUT_KEY_TACT_AEL_REPEAT */
#define A1M2_EVT_AFON_ON                0x02150017U   /* EVENT_INPUT_KEY_TACT_AFON_ON     */
#define A1M2_EVT_AFON_OFF               0x02150018U   /* EVENT_INPUT_KEY_TACT_AFON_OFF    */
#define A1M2_EVT_AFON_REPEAT            0x02150019U   /* EVENT_INPUT_KEY_TACT_AFON_REPEAT */
#define A1M2_EVT_ENLARGE_ON             0x0215001aU   /* EVENT_INPUT_KEY_TACT_ENLARGE_ON     */
#define A1M2_EVT_ENLARGE_OFF            0x0215001bU   /* EVENT_INPUT_KEY_TACT_ENLARGE_OFF    */
#define A1M2_EVT_ENLARGE_REPEAT         0x0215001cU   /* EVENT_INPUT_KEY_TACT_ENLARGE_REPEAT */

/* Control Wheels & Dials (detent pulses; no _ON/_OFF state) */
#define A1M2_EVT_WHEEL_RIGHT            0x02050000U   /* EVENT_INPUT_OTHER_WHEEL_RIGHT      (Rear wheel CW)  */
#define A1M2_EVT_WHEEL_LEFT             0x02050001U   /* EVENT_INPUT_OTHER_WHEEL_LEFT       (Rear wheel CCW) */
#define A1M2_EVT_WHEEL2_RIGHT           0x02050002U   /* EVENT_INPUT_OTHER_WHEEL2_RIGHT     (Front dial CW)  */
#define A1M2_EVT_WHEEL2_LEFT            0x02050003U   /* EVENT_INPUT_OTHER_WHEEL2_LEFT      (Front dial CCW) */
#define A1M2_EVT_WHEEL3_RIGHT           0x02050004U   /* EVENT_INPUT_OTHER_WHEEL3_RIGHT     (Rear dial CW)   */
#define A1M2_EVT_WHEEL3_LEFT            0x02050005U   /* EVENT_INPUT_OTHER_WHEEL3_LEFT      (Rear dial CCW)  */
#define A1M2_EVT_WHEEL2_SUB_RIGHT       0x02050006U   /* EVENT_INPUT_OTHER_WHEEL2_SUB_RIGHT (EV/Sub dial CW) */
#define A1M2_EVT_WHEEL2_SUB_LEFT        0x02050007U   /* EVENT_INPUT_OTHER_WHEEL2_SUB_LEFT  (EV/Sub dial CCW)*/

/* Other Body Switches & Dials */
#define A1M2_EVT_LOCK_ON                0x02060000U   /* EVENT_INPUT_TACT_LOCK_ON  */
#define A1M2_EVT_LOCK_OFF               0x02060001U   /* EVENT_INPUT_TACT_LOCK_OFF */
#define A1M2_EVT_CAP_ON                 0x02070000U   /* EVENT_INPUT_TACT_CAP_ON  (Capture key — verify vs shutter on HW) */
#define A1M2_EVT_CAP_OFF                0x020f0007U   /* EVENT_INPUT_TACT_CAP_OFF */
#define A1M2_EVT_POWER_ON               0x020f0004U   /* EVENT_INPUT_TACT_POWER_ON  */
#define A1M2_EVT_POWER_OFF              0x020f0005U   /* EVENT_INPUT_TACT_POWER_OFF */
#define A1M2_EVT_EYE_CONTACT_ON         0x020f000eU   /* EVENT_INPUT_OTHER_EYE_CONTACT_ON  */
#define A1M2_EVT_EYE_CONTACT_OFF        0x020f000fU   /* EVENT_INPUT_OTHER_EYE_CONTACT_OFF */
#define A1M2_EVT_MODE_DIAL              0x02240000U   /* EVENT_INPUT_OTHER_MODE_DIAL       */
#define A1M2_EVT_DRIVE_DIAL             0x02240004U   /* EVENT_INPUT_DIAL_DRIVE_MODE       */
#define A1M2_EVT_AF_MF_SLIDE            0x02240005U   /* EVENT_INPUT_SLIDE_AF_MF_MODE      */
#define A1M2_EVT_EV_COMP_SLIDE          0x02240006U   /* EVENT_INPUT_SLI_EV_COMPENSATION   */

/* ============================================================================
 * 6. Storage, RAM Disk, and PrFILE2 (SD / CFexpress) Access
 * ============================================================================ */

/* RAM disk (tmpfs mounted by /sbin/init2: `mount -t tmpfs none /tmp_wbshd`) */
#define A1M2_RAMDISK_WBSHD              "/tmp_wbshd"

/*
 * WARNING: /tmp is NOT a RAM disk on A1 II!
 * /sbin/initrc/fstab mounts `/dev/nflasha10` (eMMC vfat, rw,sync) on /tmp, /etc, and /var.
 * Keep ALL runtime temporary files, logs, and Doom staging artifacts on /tmp_wbshd!
 */
#define A1M2_FLASH_TMP_PATH             "/tmp"
#define A1M2_FLASH_JIRITSU_PATH         "/tmp/jiritsu"

/*
 * SD / CFexpress Type A cards are managed in userspace by Sony's PrFILE2 stack
 * (libInfraFsys.so), NOT Linux VFS mount(2) under /mnt or /nmnt during normal camera mode.
 * Access WAD files read-only via Fsys_Open / Fsys_Read / Fsys_Seek / Fsys_Close (resolved via
 * dlsym(NULL, "Fsys_*") or appFw.so PLT), using PrFILE2 drive prefixes "A:/..." / "B:/...".
 */
#define A1M2_SYM_FSYS_OPEN              "Fsys_Open"
#define A1M2_SYM_FSYS_READ              "Fsys_Read"
#define A1M2_SYM_FSYS_SEEK              "Fsys_Seek"
#define A1M2_SYM_FSYS_CLOSE             "Fsys_Close"
#define A1M2_SYM_FSYS_STAT              "Fsys_Stat"
#define A1M2_SYM_FSYS_GET_MOUNT_DRIVES  "Fsys_GetMountDrives"
#define A1M2_SYM_FSYS_GET_DRIVE_LETTER  "Fsys_GetDriveLetter"

#define A1M2_FSYS_OPEN_RDONLY           0x00000001U   /* Verified at appFw.so 0x25a8014 -> 0x332983c -> Fsys_Open */
#define A1M2_FSYS_SEEK_SET              0
#define A1M2_FSYS_SEEK_CUR              1
#define A1M2_FSYS_SEEK_END              2

#define A1M2_PRFILE_DRIVE_A             "A:/"
#define A1M2_PRFILE_DRIVE_B             "B:/"

/* Underlying raw block devices referenced by libInfraMediaCommon.so / libInfraFsys.so (DO NOT WRITE!) */
#define A1M2_DEV_SD_SLOT1_PREFIX        "/dev/mmcb"
#define A1M2_DEV_SD_SLOT2_PREFIX        "/dev/mmcc"
#define A1M2_DEV_CFEXPRESS_0            "/dev/nvme0n1"
#define A1M2_DEV_CFEXPRESS_1            "/dev/nvme1n1"

#ifdef __cplusplus
}
#endif

#endif /* A1M2_400_ADDRS_H */
