/*
 * a1m2_doom_loader.c — Freestanding AArch64 RAM-Only DOOM Hook Install / Putback Helper
 *
 * Compiled twice with Zig cc (-nostdlib -ffreestanding -fPIC -shared):
 *   -DMODE_INSTALL=1  -> build/libJit_a1m2_doom_install.so
 *   -DMODE_PUTBACK=1  -> build/libJit_a1m2_doom_putback.so
 *
 * Strictly RAM-only via USB service mode (/tmp/jiritsu/libJit.so loaded once & deleted):
 *   - Writes status log ONLY to /tmp_wbshd/readcheck_result.txt (O_WRONLY | O_CREAT | O_EXCL).
 *   - NEVER touches flash, /etc/ld.so.preload, /setting/, Backup.bin, or SD/CFexpress cards.
 *   - NEVER dlopen()s anything from SD/CFexpress — ONLY the USB-staged RAM-disk file
 *     /tmp_wbshd/doom_a1m2.so.
 *   - Enforces exact stock guard words + zero-cave checks, read-back verification, icache
 *     maintenance (dc cvau; dsb ish; ic ivau; dsb ish; isb), and atomic rollback on error.
 */

#include "../include/a1m2_400_addrs.h"
#include "../include/a1m2_doom_shared.h"
#include "../build/a1m2_doom_stub_gen.h"

#if !defined(MODE_INSTALL) && !defined(MODE_PUTBACK)
#error "Define either -DMODE_INSTALL=1 or -DMODE_PUTBACK=1"
#endif

#define RESULT_PATH     "/tmp_wbshd/readcheck_result.txt"
#define DOOM_SO_PATH    "/tmp_wbshd/doom_a1m2.so"
#define TOTAL_CAP       (64UL * 1024UL)
#define MAPS_CAP        (512UL * 1024UL)

typedef unsigned char  u8;
typedef unsigned int   u32;
typedef unsigned long  u64;
typedef long           i64;

/* AArch64 Linux syscalls (asm-generic/unistd.h) */
#define NR_openat       56
#define NR_close        57
#define NR_read         63
#define NR_write        64
#define NR_pread64      67
#define NR_pwrite64     68
#define NR_geteuid      175
#define NR_munmap       215
#define NR_mmap         222

#define AT_FDCWD        (-100)
#define F_RDONLY        0
#define F_RDWR          2
#define F_NEW           (1 | 0x40 | 0x80)  /* O_WRONLY | O_CREAT | O_EXCL */
#define PROT_RW         3                  /* PROT_READ | PROT_WRITE */
#define MAP_PRIV_ANON   0x22               /* MAP_PRIVATE | MAP_ANONYMOUS */
#define RTLD_NOW_LOCAL  2                  /* RTLD_NOW (2) | RTLD_LOCAL (0) */

static i64 sc(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f)
{
    register i64 x8 __asm__("x8") = n;
    register i64 x0 __asm__("x0") = a;
    register i64 x1 __asm__("x1") = b;
    register i64 x2 __asm__("x2") = c;
    register i64 x3 __asm__("x3") = d;
    register i64 x4 __asm__("x4") = e;
    register i64 x5 __asm__("x5") = f;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory", "cc");
    return x0;
}

static i64 sys_open(const char *p, int flags, int mode)
{
    return sc(NR_openat, AT_FDCWD, (i64)p, flags, mode, 0, 0);
}
static i64 sys_read(int fd, void *b, u64 n)        { return sc(NR_read, fd, (i64)b, (i64)n, 0, 0, 0); }
static i64 sys_write(int fd, const void *b, u64 n) { return sc(NR_write, fd, (i64)b, (i64)n, 0, 0, 0); }
static i64 sys_pwrite(int fd, const void *b, u64 n, u64 off)
{
    return sc(NR_pwrite64, fd, (i64)b, (i64)n, (i64)off, 0, 0);
}
static i64 sys_close(int fd)                       { return sc(NR_close, fd, 0, 0, 0, 0, 0); }
static i64 sys_geteuid(void)                       { return sc(NR_geteuid, 0, 0, 0, 0, 0, 0); }

#ifdef MODE_INSTALL
static i64 sys_mmap_anon_rw(u64 len)
{
    i64 r = sc(NR_mmap, 0, (i64)len, PROT_RW, MAP_PRIV_ANON, -1, 0);
    return (r < 0 && r > -4096) ? -1 : r;
}
static i64 sys_munmap(void *p, u64 len)            { return sc(NR_munmap, (i64)p, (i64)len, 0, 0, 0, 0); }
#endif

/* ============================================================================
 * Output Helpers (writes ONLY to /tmp_wbshd/readcheck_result.txt)
 * ============================================================================ */

static int out_fd = -1;
static u64 out_total = 0;

static u64 slen(const char *s)
{
    u64 n = 0;
    while (s[n]) n++;
    return n;
}

__attribute__((noinline)) static void put(const void *b, u64 n)
{
    if (out_fd < 0 || out_total >= TOTAL_CAP) return;
    if (n > TOTAL_CAP - out_total) n = TOTAL_CAP - out_total;
    const u8 *p = (const u8 *)b;
    while (n) {
        i64 w = sys_write(out_fd, p, n);
        if (w <= 0) { out_fd = -1; return; }
        p += w;
        n -= (u64)w;
        out_total += (u64)w;
    }
}

static void puts_(const char *s) { put(s, slen(s)); }

static void putnum(i64 v)
{
    char t[24];
    int i = 23;
    int neg = v < 0;
    u64 u = neg ? (u64)(-v) : (u64)v;
    t[i] = 0;
    do { t[--i] = (char)('0' + (u % 10)); u /= 10; } while (u);
    if (neg) t[--i] = '-';
    puts_(t + i);
}

static void puthex64(u64 v)
{
    static const char d[] = "0123456789abcdef";
    char buf[18];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[2 + i] = d[(v >> (60 - 4 * i)) & 0xFU];
    }
    put(buf, 18);
}

static void puthex32(u32 v)
{
    static const char d[] = "0123456789abcdef";
    char buf[10];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 8; i++) {
        buf[2 + i] = d[(v >> (28 - 4 * i)) & 0xFU];
    }
    put(buf, 10);
}

/* ============================================================================
 * Memory, Cache Maintenance & /proc/self/maps Helpers
 * ============================================================================ */

__attribute__((noinline)) static void sync_icache(u64 addr, u64 len)
{
    const u64 step = 16UL; /* conservative line stride covers 16/32/64-byte cachelines */
    u64 start = addr & ~(step - 1UL);
    u64 end = addr + len;
    for (u64 p = start; p < end; p += step) {
        __asm__ volatile("dc cvau, %0" : : "r"(p) : "memory");
    }
    __asm__ volatile("dsb ish" : : : "memory");
    for (u64 p = start; p < end; p += step) {
        __asm__ volatile("ic ivau, %0" : : "r"(p) : "memory");
    }
    __asm__ volatile("dsb ish" : : : "memory");
    __asm__ volatile("isb" : : : "memory");
}

static int ends_with(const char *s, u64 sl, const char *sfx)
{
    u64 n = slen(sfx);
    if (n > sl) return 0;
    for (u64 i = 0; i < n; i++) {
        if (s[sl - n + i] != sfx[i]) return 0;
    }
    return 1;
}

static int parse_hex(const char **pp, u64 *out)
{
    const char *p = *pp;
    u64 v = 0;
    int n = 0;
    for (;; p++, n++) {
        char c = *p;
        u32 d;
        if (c >= '0' && c <= '9') d = (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
    }
    *pp = p;
    *out = v;
    return n;
}

struct map_info {
    u64 appfw_lo, appfw_hi;
    u64 libobj_lo, libobj_hi;
    int appfw_ok, libobj_ok;
};

static void find_libs(struct map_info *mi)
{
    static u8 buf[4096];
    static char line[512];
    u64 n = 0, got = 0;
    int over = 0;

    mi->appfw_lo = mi->appfw_hi = 0;
    mi->libobj_lo = mi->libobj_hi = 0;
    mi->appfw_ok = mi->libobj_ok = 0;

    i64 fd = sys_open("/proc/self/maps", F_RDONLY, 0);
    if (fd < 0) return;

    for (;;) {
        i64 r = sys_read((int)fd, buf, sizeof(buf));
        if (r <= 0) break;
        got += (u64)r;
        for (i64 i = 0; i < r; i++) {
            char c = (char)buf[i];
            if (c != '\n') {
                if (n + 1 < sizeof(line)) line[n++] = c;
                else over = 1;
                continue;
            }
            line[n] = 0;
            if (!over && n > 0) {
                const char *p = line;
                u64 a = 0, b = 0, off = 0;
                char perms[5] = { 0, 0, 0, 0, 0 };
                if (parse_hex(&p, &a) && *p++ == '-' && parse_hex(&p, &b) && *p++ == ' ') {
                    int okp = 1;
                    for (int k = 0; k < 4; k++) {
                        if (!*p) { okp = 0; break; }
                        perms[k] = *p++;
                    }
                    if (okp && *p++ == ' ' && parse_hex(&p, &off) && off == 0 && b > a && perms[0] == 'r') {
                        if (!mi->appfw_ok && ends_with(line, n, "/appFw.so")) {
                            mi->appfw_lo = a;
                            mi->appfw_hi = b;
                            mi->appfw_ok = 1;
                        }
                        if (!mi->libobj_ok && ends_with(line, n, "/libObj.so")) {
                            mi->libobj_lo = a;
                            mi->libobj_hi = b;
                            mi->libobj_ok = 1;
                        }
                    }
                }
            }
            n = 0;
            over = 0;
        }
        if (got >= MAPS_CAP) break;
    }
    sys_close((int)fd);
}

static int cave_matches_stub_template(const volatile u8 *cave)
{
    for (u64 i = 0; i < DOOM_STUB_LEN; i++) {
        if (i >= DOOM_STUB_CTRL_PTR_OFF && i < DOOM_STUB_CTRL_PTR_OFF + 8UL) {
            continue; /* 64-bit runtime ctrl pointer slot */
        }
        if (cave[i] != DOOM_STUB_BYTES[i]) {
            return 0;
        }
    }
    return 1;
}

static int cave_is_all_zero(const volatile u8 *cave)
{
    for (u64 i = 0; i < DOOM_STUB_LEN; i++) {
        if (cave[i] != 0U) {
            return 0;
        }
    }
    return 1;
}

static int mem_eq_vol(const volatile u8 *a, const u8 *b, u64 len)
{
    for (u64 i = 0; i < len; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

__attribute__((noinline)) static int write_and_verify(int pm, u64 dst, const u8 *src, u64 len)
{
    if (sys_pwrite(pm, src, len, dst) != (i64)len) {
        return 0;
    }
    if (!mem_eq_vol((const volatile u8 *)dst, src, len)) {
        return 0;
    }
    sync_icache(dst, len);
    return 1;
}

/* ============================================================================
 * MODE_INSTALL: Guard Check -> Alloc Ctrl -> Optional dlopen -> Write Cave -> Write Hook
 * ============================================================================ */

#ifdef MODE_INSTALL
typedef void *(*dlopen_fn_t)(const char *filename, int flags);
typedef void *(*dlsym_fn_t)(void *handle, const char *symbol);
typedef int   (*doom_init_fn_t)(a1m2_doom_ctrl_t *ctrl);

static void run_install(void)
{
    puts_("doom_install v1 ILCE-1M2 4.00; RAM-only\n");
    puts_("euid "); putnum(sys_geteuid()); puts_("\n");

    struct map_info mi;
    find_libs(&mi);
    if (!mi.appfw_ok) {
        puts_("REFUSED: appFw.so not found in /proc/self/maps; nothing written\n");
        return;
    }
    puts_("appFw.so "); puthex64(mi.appfw_lo); puts_("-"); puthex64(mi.appfw_hi); puts_("\n");
    if (mi.libobj_ok) {
        puts_("libObj.so "); puthex64(mi.libobj_lo); puts_("-"); puthex64(mi.libobj_hi); puts_("\n");
    }
    if (mi.appfw_hi - mi.appfw_lo < A1M2_APPFW_CAVE_END) {
        puts_("REFUSED: appFw.so mapping too short for cave; nothing written\n");
        return;
    }

    const volatile u32 *pie  = (const volatile u32 *)(mi.appfw_lo + A1M2_APPFW_PROCESS_INPUT_EVENT);
    const volatile u8  *cave = (const volatile u8  *)(mi.appfw_lo + A1M2_APPFW_CAVE_START);
    u32 w0 = pie[0], w1 = pie[1], w2 = pie[2], w3 = pie[3];

    puts_("pie words "); puthex32(w0); puts_(" "); puthex32(w1); puts_(" ");
    puthex32(w2); puts_(" "); puthex32(w3); puts_("\n");

    /* Verify trailing guard words always match stock 4.00 */
    if (w1 != A1M2_GUARD_PIE_1 || w2 != A1M2_GUARD_PIE_2 || w3 != A1M2_GUARD_PIE_3) {
        puts_("REFUSED: guard mismatch at process_input_event+4..+12; nothing written\n");
        return;
    }

    /* Idempotency check: already installed? */
    if (w0 == DOOM_HOOK_NEW_WORD && cave_matches_stub_template(cave)) {
        puts_("NOTHING TO DO: doom hook already installed\n");
        return;
    }

    /* Strict stock guard check before writing a single byte */
    if (w0 != A1M2_GUARD_PIE_0) {
        puts_("REFUSED: guard mismatch at process_input_event+0; nothing written\n");
        return;
    }
    if (!cave_is_all_zero(cave)) {
        puts_("REFUSED: guard mismatch (cave contains non-zero bytes); nothing written\n");
        return;
    }

    i64 pm = sys_open("/proc/self/mem", F_RDWR, 0);
    if (pm < 0) {
        puts_("REFUSED: open /proc/self/mem failed "); putnum(pm); puts_("; nothing written\n");
        return;
    }

    i64 ctrl_va = sys_mmap_anon_rw(4096UL);
    if (ctrl_va == -1) {
        puts_("REFUSED: anonymous mmap for ctrl failed; nothing written\n");
        sys_close((int)pm);
        return;
    }
    u8 *cp = (u8 *)ctrl_va;
    for (u64 i = 0; i < 4096UL; i++) cp[i] = 0;

    a1m2_doom_ctrl_t *ctrl = (a1m2_doom_ctrl_t *)ctrl_va;
    ctrl->magic       = A1M2_DOOM_CTRL_MAGIC;
    ctrl->version     = A1M2_DOOM_CTRL_VERSION;
    ctrl->appfw_base  = mi.appfw_lo;
    ctrl->libobj_base = mi.libobj_ok ? mi.libobj_lo : 0UL;
    puts_("ctrl allocated at "); puthex64((u64)ctrl_va); puts_("\n");

    /* Stage RAM-only doom_a1m2.so if present on /tmp_wbshd (NEVER from SD card) */
    i64 probe_fd = sys_open(DOOM_SO_PATH, F_RDONLY, 0);
    if (probe_fd >= 0) {
        sys_close((int)probe_fd);
        dlopen_fn_t fn_dlopen = (dlopen_fn_t)(mi.appfw_lo + A1M2_APPFW_PLT_DLOPEN);
        dlsym_fn_t  fn_dlsym  = (dlsym_fn_t)(mi.appfw_lo + A1M2_APPFW_PLT_DLSYM);
        void *handle = fn_dlopen(DOOM_SO_PATH, RTLD_NOW_LOCAL);
        puts_("dlopen(" DOOM_SO_PATH ") = "); puthex64((u64)handle); puts_("\n");
        if (handle) {
            doom_init_fn_t          fn_init     = (doom_init_fn_t)fn_dlsym(handle, "a1m2_doom_init");
            a1m2_doom_on_event_fn_t fn_on_ev    = (a1m2_doom_on_event_fn_t)fn_dlsym(handle, "a1m2_doom_on_input_event");
            a1m2_doom_shutdown_fn_t fn_shutdown = (a1m2_doom_shutdown_fn_t)fn_dlsym(handle, "a1m2_doom_shutdown");
            ctrl->doom_dl_handle = handle;
            ctrl->on_event_fn    = fn_on_ev;
            ctrl->shutdown_fn    = fn_shutdown;
            puts_("syms init="); puthex64((u64)fn_init);
            puts_(" on_ev="); puthex64((u64)fn_on_ev);
            puts_(" shutdown="); puthex64((u64)fn_shutdown); puts_("\n");
            if (fn_init) {
                int irc = fn_init(ctrl);
                puts_("a1m2_doom_init rc="); putnum(irc); puts_("\n");
            }
        }
    } else {
        puts_("NOTE: " DOOM_SO_PATH " absent; installing stub in stub-only mode\n");
    }

    /* Assemble final stub image with ctrl pointer baked into CTRL_PTR_OFF */
    u8 stub_img[DOOM_STUB_LEN];
    u8 zeros[DOOM_STUB_LEN];
    for (u64 i = 0; i < DOOM_STUB_LEN; i++) {
        stub_img[i] = DOOM_STUB_BYTES[i];
        zeros[i] = 0;
    }
    u64 cval = (u64)ctrl_va;
    for (u64 k = 0; k < 8UL; k++) {
        stub_img[DOOM_STUB_CTRL_PTR_OFF + k] = (u8)((cval >> (8UL * k)) & 0xFFUL);
    }

    u64 cave_va = mi.appfw_lo + A1M2_APPFW_CAVE_START;
    u64 hook_va = mi.appfw_lo + A1M2_APPFW_PROCESS_INPUT_EVENT;

    /* Step 1: Write cave stub first (hook not yet active) */
    if (!write_and_verify((int)pm, cave_va, stub_img, DOOM_STUB_LEN)) {
        puts_("!! cave write or read-back failed; rolling back\n");
        (void)write_and_verify((int)pm, cave_va, zeros, DOOM_STUB_LEN);
        if (ctrl->shutdown_fn) ctrl->shutdown_fn();
        sys_munmap((void *)ctrl_va, 4096UL);
        sys_close((int)pm);
        puts_("NOT DONE: cave write failed; rolled back\n");
        return;
    }
    puts_("cave written and verified ("); putnum((i64)DOOM_STUB_LEN); puts_(" bytes)\n");

    /* Step 2: Write 4-byte branch hook at process_input_event */
    if (!write_and_verify((int)pm, hook_va, DOOM_HOOK_NEW_BYTES, 4UL)) {
        puts_("!! hook write or read-back failed; rolling back\n");
        int rb_h = write_and_verify((int)pm, hook_va, DOOM_HOOK_OLD_BYTES, 4UL);
        int rb_c = write_and_verify((int)pm, cave_va, zeros, DOOM_STUB_LEN);
        if (ctrl->shutdown_fn) ctrl->shutdown_fn();
        sys_munmap((void *)ctrl_va, 4096UL);
        sys_close((int)pm);
        puts_((rb_h && rb_c) ? "NOT DONE: hook write failed; every byte rolled back\n"
                             : "!! UNDO INCOMPLETE; cold boot camera\n");
        return;
    }

    sys_close((int)pm);
    puts_("DONE: doom hook installed\n");
}
#endif

/* ============================================================================
 * MODE_PUTBACK: Restore Hook First -> Shutdown Runtime -> Zero Cave Byte-for-Byte
 * ============================================================================ */

#ifdef MODE_PUTBACK
static void run_putback(void)
{
    puts_("doom_putback v1 ILCE-1M2 4.00; RAM-only\n");
    puts_("euid "); putnum(sys_geteuid()); puts_("\n");

    struct map_info mi;
    find_libs(&mi);
    if (!mi.appfw_ok) {
        puts_("REFUSED: appFw.so not found in /proc/self/maps; nothing written\n");
        return;
    }
    puts_("appFw.so "); puthex64(mi.appfw_lo); puts_("-"); puthex64(mi.appfw_hi); puts_("\n");
    if (mi.appfw_hi - mi.appfw_lo < A1M2_APPFW_CAVE_END) {
        puts_("REFUSED: appFw.so mapping too short for cave; nothing written\n");
        return;
    }

    const volatile u32 *pie  = (const volatile u32 *)(mi.appfw_lo + A1M2_APPFW_PROCESS_INPUT_EVENT);
    const volatile u8  *cave = (const volatile u8  *)(mi.appfw_lo + A1M2_APPFW_CAVE_START);
    u32 w0 = pie[0], w1 = pie[1], w2 = pie[2], w3 = pie[3];

    puts_("pie words "); puthex32(w0); puts_(" "); puthex32(w1); puts_(" ");
    puthex32(w2); puts_(" "); puthex32(w3); puts_("\n");

    if (w1 != A1M2_GUARD_PIE_1 || w2 != A1M2_GUARD_PIE_2 || w3 != A1M2_GUARD_PIE_3) {
        puts_("REFUSED: guard mismatch at process_input_event+4..+12; nothing written\n");
        return;
    }

    /* Already stock? */
    if (w0 == A1M2_GUARD_PIE_0) {
        if (cave_is_all_zero(cave)) {
            puts_("NOTHING TO DO: appFw.so is already stock\n");
        } else {
            puts_("REFUSED: stock hook with foreign cave bytes; nothing written\n");
        }
        return;
    }

    /* Must hold our exact installed hook and stub template */
    if (w0 != DOOM_HOOK_NEW_WORD) {
        puts_("REFUSED: foreign instruction at process_input_event+0; nothing written\n");
        return;
    }
    if (!cave_matches_stub_template(cave)) {
        puts_("REFUSED: foreign bytes in cave; nothing written\n");
        return;
    }

    /* Extract ctrl pointer from the cave literal slot BEFORE zeroing */
    u64 ctrl_va = 0;
    for (u64 k = 0; k < 8UL; k++) {
        ctrl_va |= ((u64)cave[DOOM_STUB_CTRL_PTR_OFF + k]) << (8UL * k);
    }
    puts_("ctrl read from cave: "); puthex64(ctrl_va); puts_("\n");

    i64 pm = sys_open("/proc/self/mem", F_RDWR, 0);
    if (pm < 0) {
        puts_("REFUSED: open /proc/self/mem failed "); putnum(pm); puts_("; nothing written\n");
        return;
    }

    u64 hook_va = mi.appfw_lo + A1M2_APPFW_PROCESS_INPUT_EVENT;
    u64 cave_va = mi.appfw_lo + A1M2_APPFW_CAVE_START;

    /* Step 1: Restore original `sub sp, sp, #0x480` FIRST so no thread enters cave */
    if (!write_and_verify((int)pm, hook_va, DOOM_HOOK_OLD_BYTES, 4UL)) {
        puts_("!! hook restore failed; cave left intact for safety\n");
        sys_close((int)pm);
        return;
    }
    puts_("hook restored and verified\n");

    /* Step 2: Shut down runtime cleanly if ctrl block is valid */
    if (ctrl_va != 0 && (ctrl_va & 7UL) == 0) {
        a1m2_doom_ctrl_t *ctrl = (a1m2_doom_ctrl_t *)ctrl_va;
        if (ctrl->magic == A1M2_DOOM_CTRL_MAGIC) {
            ctrl->active = 0U;
            a1m2_doom_shutdown_fn_t fn_sd = ctrl->shutdown_fn;
            ctrl->on_event_fn = (a1m2_doom_on_event_fn_t)0;
            ctrl->shutdown_fn = (a1m2_doom_shutdown_fn_t)0;
            if (fn_sd) {
                puts_("calling ctrl->shutdown_fn()\n");
                fn_sd();
            }
        }
    }

    /* Step 3: Zero cave bytes back to exact stock all-zero tail */
    u8 zeros[DOOM_STUB_LEN];
    for (u64 i = 0; i < DOOM_STUB_LEN; i++) zeros[i] = 0;
    if (!write_and_verify((int)pm, cave_va, zeros, DOOM_STUB_LEN)) {
        puts_("!! cave zeroing failed\n");
        sys_close((int)pm);
        return;
    }

    sys_close((int)pm);
    puts_("DONE: appFw.so restored byte-for-byte to stock\n");
}
#endif

static void run(void)
{
    i64 fd = sys_open(RESULT_PATH, F_NEW, 0600);
    if (fd < 0) return; /* already exists or unavailable: do nothing */
    out_fd = (int)fd;

#ifdef MODE_INSTALL
    run_install();
#else
    run_putback();
#endif

    puts_("== done\n");
    if (out_fd >= 0) sys_close(out_fd);
    out_fd = -1;
}

__attribute__((constructor)) static void doom_loader_ctor(void)
{
    run();
}
