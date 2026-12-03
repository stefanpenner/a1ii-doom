/*
 * doom_recon.c — Strictly READ-ONLY Sony A1 II (ILCE-1M2) Firmware 4.00 DOOM Recon Helper
 *
 * Loaded once via USB service mode (/tmp/jiritsu/libJit.so) and deleted immediately in the same
 * USB session. Follows the CT6/a1m2read safety discipline:
 *   - Writes ONLY /tmp_wbshd/readcheck_result.txt (O_WRONLY | O_CREAT | O_EXCL).
 *   - If that file already exists, returns immediately doing nothing.
 *   - ZERO writable mmaps, ZERO /dev/mem access, ZERO flash writes, ZERO coprocessor transfers.
 *   - Only reads /proc, /sys, /dev directory listings, mapped appFw.so/libObj.so guard words,
 *     and (only after guards pass) calls read-only GRM display query & PrFILE2 Fsys_Open(RDONLY).
 */

#include "../include/a1m2_400_addrs.h"

#define RESULT_PATH "/tmp_wbshd/readcheck_result.txt"
#define TOTAL_CAP   (256UL * 1024UL)
#define FILE_CAP    (32UL * 1024UL)
#define MAPS_CAP    (256UL * 1024UL)

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef unsigned long  u64;
typedef long           i64;

/* AArch64 Linux syscalls (asm-generic/unistd.h) */
#define NR_statfs      43
#define NR_openat      56
#define NR_close       57
#define NR_getdents64  61
#define NR_read        63
#define NR_write       64
#define NR_geteuid     175

#define AT_FDCWD       (-100)
#define F_RDONLY       0
#define F_DIR          (0 | 0x4000)      /* O_RDONLY | O_DIRECTORY on arm64 */
#define F_NEW          (1 | 0x40 | 0x80) /* O_WRONLY | O_CREAT | O_EXCL */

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

static i64 sys_open(const char *p, int flags, int mode) { return sc(NR_openat, AT_FDCWD, (i64)p, flags, mode, 0, 0); }
static i64 sys_read(int fd, void *b, u64 n)             { return sc(NR_read, fd, (i64)b, (i64)n, 0, 0, 0); }
static i64 sys_write(int fd, const void *b, u64 n)      { return sc(NR_write, fd, (i64)b, (i64)n, 0, 0, 0); }
static i64 sys_close(int fd)                            { return sc(NR_close, fd, 0, 0, 0, 0, 0); }
static i64 sys_getdents64(int fd, void *b, u64 n)       { return sc(NR_getdents64, fd, (i64)b, (i64)n, 0, 0, 0); }
static i64 sys_statfs(const char *p, void *b)           { return sc(NR_statfs, (i64)p, (i64)b, 0, 0, 0, 0); }
static i64 sys_geteuid(void)                            { return sc(NR_geteuid, 0, 0, 0, 0, 0, 0); }

/* ------------------------------------------------------------------ output helpers */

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

static int starts_with(const char *s, const char *pfx)
{
    while (*pfx) {
        if (*s++ != *pfx++) return 0;
    }
    return 1;
}

static int contains(const char *s, u64 sl, const char *sub)
{
    u64 n = slen(sub);
    if (n == 0 || n > sl) return 0;
    for (u64 i = 0; i + n <= sl; i++) {
        u64 j = 0;
        while (j < n && s[i + j] == sub[j]) j++;
        if (j == n) return 1;
    }
    return 0;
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

/* ------------------------------------------------------------------ file & directory readers */

static u8 iobuf[4096];

static void copy_file(const char *path, u64 cap)
{
    puts_("== file "); puts_(path); puts_("\n");
    i64 fd = sys_open(path, F_RDONLY, 0);
    if (fd < 0) { puts_("!! open failed "); putnum(fd); puts_("\n"); return; }
    u64 got = 0;
    for (;;) {
        u64 want = sizeof(iobuf);
        if (want > cap - got) want = cap - got;
        if (!want) { puts_("\n!! truncated\n"); break; }
        i64 r = sys_read((int)fd, iobuf, want);
        if (r <= 0) break;
        put(iobuf, (u64)r);
        got += (u64)r;
    }
    sys_close((int)fd);
    puts_("\n== end "); putnum((i64)got); puts_(" bytes\n");
}

struct dirent64_ {
    u64 ino;
    i64 off;
    u16 reclen;
    u8  type;
    char name[];
};

static int dev_interesting(const char *n)
{
    static const char *const pfx[] = {
        "fb", "dri", "grm", "osd", "gpe", "dmm", "mmc", "nvme", "input", "vdf"
    };
    for (u64 i = 0; i < sizeof(pfx) / sizeof(pfx[0]); i++) {
        if (starts_with(n, pfx[i])) return 1;
    }
    return 0;
}

static void list_dir(const char *path, int filter_dev)
{
    puts_("== dir "); puts_(path); puts_("\n");
    i64 fd = sys_open(path, F_DIR, 0);
    if (fd < 0) { puts_("  (unavailable: "); putnum(fd); puts_(")\n"); return; }
    int shown = 0, total = 0;
    for (;;) {
        i64 r = sys_getdents64((int)fd, iobuf, sizeof(iobuf));
        if (r <= 0) break;
        for (i64 o = 0; o < r;) {
            struct dirent64_ *d = (struct dirent64_ *)(iobuf + o);
            if (d->reclen == 0) break;
            const char *n = d->name;
            int dot = (n[0] == '.' && (n[1] == 0 || (n[1] == '.' && n[2] == 0)));
            if (!dot) {
                total++;
                if (!filter_dev || dev_interesting(n)) {
                    puts_("  "); puts_(n); puts_("\n");
                    shown++;
                }
            }
            o += d->reclen;
        }
    }
    sys_close((int)fd);
    puts_("  total="); putnum(total); puts_(" shown="); putnum(shown); puts_("\n");
}

static void probe_statfs(const char *path)
{
    u64 st[16];
    for (int i = 0; i < 16; i++) st[i] = 0;
    puts_("== statfs "); puts_(path); puts_("\n");
    i64 r = sys_statfs(path, st);
    if (r < 0) { puts_("  statfs failed "); putnum(r); puts_("\n"); return; }
    u64 bsize = st[1];
    u64 total = st[2] * bsize;
    u64 bfree = st[3] * bsize;
    u64 avail = st[4] * bsize;
    puts_("  f_type="); puthex64(st[0]);
    puts_(" bsize="); putnum((i64)bsize);
    puts_(" total="); putnum((i64)total);
    puts_(" free="); putnum((i64)bfree);
    puts_(" avail="); putnum((i64)avail);
    puts_("\n");
}

/* ------------------------------------------------------------------ /proc/self/maps parser */

struct map_info {
    u64 appfw_lo, appfw_hi;
    u64 libobj_lo, libobj_hi;
    int appfw_ok, libobj_ok;
};

static void scan_maps(struct map_info *mi)
{
    static char line[512];
    u64 n = 0;
    int over = 0;
    u64 lines_total = 0;

    mi->appfw_lo = mi->appfw_hi = 0;
    mi->libobj_lo = mi->libobj_hi = 0;
    mi->appfw_ok = mi->libobj_ok = 0;

    puts_("== maps (filtered display/camera libs)\n");
    i64 fd = sys_open("/proc/self/maps", F_RDONLY, 0);
    if (fd < 0) { puts_("!! open /proc/self/maps failed "); putnum(fd); puts_("\n"); return; }

    u64 got = 0;
    for (;;) {
        i64 r = sys_read((int)fd, iobuf, sizeof(iobuf));
        if (r <= 0) break;
        got += (u64)r;
        for (i64 i = 0; i < r; i++) {
            char c = (char)iobuf[i];
            if (c != '\n') {
                if (n + 1 < sizeof(line)) line[n++] = c;
                else over = 1;
                continue;
            }
            line[n] = 0;
            lines_total++;
            if (!over && n > 0) {
                if (contains(line, n, "appFw.so") || contains(line, n, "libObj.so") ||
                    contains(line, n, "libgpe.so") || contains(line, n, "libInfraFsys.so") ||
                    contains(line, n, "libsencore.so") || contains(line, n, "libJiritsu.so") ||
                    contains(line, n, "libc-") || contains(line, n, "libpthread-")) {
                    puts_("  "); puts_(line); puts_("\n");
                }
                /* Parse start-end perms off ... path */
                const char *p = line;
                u64 a = 0, b = 0, off = 0;
                char perms[5] = {0, 0, 0, 0, 0};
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
    puts_("  maps_lines="); putnum((i64)lines_total);
    puts_(" appFw="); puthex64(mi->appfw_lo); puts_("-"); puthex64(mi->appfw_hi);
    puts_(" libObj="); puthex64(mi->libobj_lo); puts_("-"); puthex64(mi->libobj_hi);
    puts_("\n");
}

/* ------------------------------------------------------------------ guard checks + read-only dlsym */

static int read_u32_checked(u64 base, u64 hi, u64 off, u32 *out)
{
    if (off + 4 > hi - base) return 0;
    *out = *(const volatile u32 *)(base + off);
    return 1;
}

static int check_word(const char *label, u64 base, u64 hi, u64 off, u32 want)
{
    u32 got = 0;
    puts_("  guard "); puts_(label); puts_(" @+"); puthex64(off);
    if (!read_u32_checked(base, hi, off, &got)) {
        puts_(" OUTSIDE_MAP\n");
        return 0;
    }
    puts_(" got="); puthex32(got); puts_(" want="); puthex32(want);
    if (got == want) {
        puts_(" OK\n");
        return 1;
    }
    puts_(" MISMATCH\n");
    return 0;
}

typedef void *(*dlsym_fn_t)(void *handle, const char *symbol);
typedef int   (*grm_get_on_bmp_t)(void **bmp_out);
typedef int   (*grm_bmp_get_rect_t)(void *bmp, const a1m2_bmp_rect_t **rect_out);
typedef int   (*grm_bmp_get_fmt_t)(void *bmp, u32 *fmt);
typedef int   (*grm_bmp_get_i16_t)(void *bmp, int16_t *val);
typedef int   (*grm_bmp_get_u64_t)(void *bmp, u64 *val);
typedef u32   (*fsys_get_drives_t)(void);
typedef int   (*fsys_open_t)(const char *path, void **handle_out, u32 flags);
typedef int   (*fsys_close_t)(void *handle);

static void *resolve_and_log(dlsym_fn_t fn_dlsym, const char *name)
{
    void *p = fn_dlsym((void *)0, name);
    puts_("  sym "); puts_(name); puts_(" = "); puthex64((u64)p); puts_("\n");
    return p;
}

static void run_recon(void)
{
    out_fd = (int)sys_open(RESULT_PATH, F_NEW, 0644);
    if (out_fd < 0) return; /* already exists or unavailable: do nothing */

    puts_("doom_recon v1 ILCE-1M2 4.00; strictly read-only\n");
    puts_("euid "); putnum(sys_geteuid()); puts_("\n");

    copy_file("/proc/version", FILE_CAP);
    copy_file("/proc/cmdline", FILE_CAP);
    copy_file("/proc/mounts", FILE_CAP);
    probe_statfs("/tmp_wbshd");

    list_dir("/dev", 1);
    list_dir("/dev/dri", 0);
    list_dir("/sys/class/graphics", 0);
    list_dir("/mnt", 0);
    list_dir("/nmnt", 0);

    struct map_info mi;
    scan_maps(&mi);

    int appfw_guards_ok = 0;
    int cave_zero_ok = 0;
    int libobj_guards_ok = 0;

    puts_("== appFw.so guard verification\n");
    if (mi.appfw_ok) {
        int ok = 1;
        ok &= check_word("pie_0", mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_PROCESS_INPUT_EVENT + 0,  A1M2_GUARD_PIE_0);
        ok &= check_word("pie_1", mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_PROCESS_INPUT_EVENT + 4,  A1M2_GUARD_PIE_1);
        ok &= check_word("pie_2", mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_PROCESS_INPUT_EVENT + 8,  A1M2_GUARD_PIE_2);
        ok &= check_word("pie_3", mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_PROCESS_INPUT_EVENT + 12, A1M2_GUARD_PIE_3);
        ok &= check_word("ui_0",  mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_UI_DRAW_CALLSITE + 0,     A1M2_GUARD_UI_DRAW_0);
        ok &= check_word("ui_1",  mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_UI_DRAW_CALLSITE + 4,     A1M2_GUARD_UI_DRAW_1);
        ok &= check_word("ui_2",  mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_UI_DRAW_CALLSITE + 8,     A1M2_GUARD_UI_DRAW_2);
        ok &= check_word("sm_0",  mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_SYSTEM_MODE_FN + 0,       A1M2_GUARD_SYSMODE_0);
        ok &= check_word("sm_1",  mi.appfw_lo, mi.appfw_hi, A1M2_APPFW_SYSTEM_MODE_FN + 4,       A1M2_GUARD_SYSMODE_1);
        appfw_guards_ok = ok;

        /* Verify cave [0x04d0d8b0, 0x04d0e000) is all zeros */
        u64 nonzero = 0;
        if (A1M2_APPFW_CAVE_END <= mi.appfw_hi - mi.appfw_lo) {
            const volatile u8 *cp = (const volatile u8 *)(mi.appfw_lo + A1M2_APPFW_CAVE_START);
            for (u64 i = 0; i < A1M2_APPFW_CAVE_SIZE; i++) {
                if (cp[i] != 0) nonzero++;
            }
            cave_zero_ok = (nonzero == 0);
            puts_("  cave [0x4d0d8b0..0x4d0e000) nonzero="); putnum((i64)nonzero);
            puts_(cave_zero_ok ? " ZERO_OK\n" : " DIRTY\n");
        } else {
            puts_("  cave OUTSIDE_MAP\n");
        }
    } else {
        puts_("  !! appFw.so not found in /proc/self/maps\n");
    }

    puts_("== libObj.so guard verification\n");
    if (mi.libobj_ok) {
        int ok = 1;
        ok &= check_word("on_0",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_ON_BMP,  A1M2_GUARD_LIBOBJ_GET_ON_BMP_0);
        ok &= check_word("on_1",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_ON_BMP+4,A1M2_GUARD_LIBOBJ_GET_ON_BMP_1);
        ok &= check_word("off_0",  mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_SCREEN_GET_OFF_BMP, A1M2_GUARD_LIBOBJ_GET_OFF_BMP_0);
        ok &= check_word("pr_0",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_PREPARE_RENDERING,  A1M2_GUARD_LIBOBJ_PREPARE_RENDER_0);
        ok &= check_word("pr_1",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_PREPARE_RENDERING+4,A1M2_GUARD_LIBOBJ_PREPARE_RENDER_1);
        ok &= check_word("ps_0",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_PREPARE_SWAP,       A1M2_GUARD_LIBOBJ_PREPARE_SWAP_0);
        ok &= check_word("ps_1",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_PREPARE_SWAP+4,     A1M2_GUARD_LIBOBJ_PREPARE_SWAP_1);
        ok &= check_word("sw_0",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_SWAP,               A1M2_GUARD_LIBOBJ_SWAP_0);
        ok &= check_word("sw_1",   mi.libobj_lo, mi.libobj_hi, A1M2_LIBOBJ_OFF_GRM_SWAP+4,             A1M2_GUARD_LIBOBJ_SWAP_1);
        libobj_guards_ok = ok;
    } else {
        puts_("  !! libObj.so not found in /proc/self/maps\n");
    }

    puts_("== live symbol & OSD/WAD read-only probe\n");
    if (appfw_guards_ok && A1M2_APPFW_PLT_DLSYM + 16 <= mi.appfw_hi - mi.appfw_lo) {
        dlsym_fn_t fn_dlsym = (dlsym_fn_t)(mi.appfw_lo + A1M2_APPFW_PLT_DLSYM);

        grm_get_on_bmp_t   fn_get_on  = (grm_get_on_bmp_t)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_SCREEN_GET_ON_BMP);
        grm_bmp_get_rect_t fn_rect    = (grm_bmp_get_rect_t)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_BMP_GET_RECT);
        grm_bmp_get_fmt_t  fn_fmt     = (grm_bmp_get_fmt_t)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_BMP_GET_FORMAT);
        grm_bmp_get_i16_t  fn_rowpx   = (grm_bmp_get_i16_t)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_BMP_GET_ROW_PIXELS);
        grm_bmp_get_u64_t  fn_size    = (grm_bmp_get_u64_t)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_BMP_GET_SIZE);
        grm_bmp_get_u64_t  fn_phys    = (grm_bmp_get_u64_t)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_BMP_GET_PHYS);
        (void)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_BMP_WRITE_LOCK);
        (void)resolve_and_log(fn_dlsym, A1M2_SYM_GRM_FBRM_LOCK_SWAP);
        fsys_get_drives_t  fn_drives  = (fsys_get_drives_t)resolve_and_log(fn_dlsym, A1M2_SYM_FSYS_GET_MOUNT_DRIVES);
        fsys_open_t        fn_fopen   = (fsys_open_t)resolve_and_log(fn_dlsym, A1M2_SYM_FSYS_OPEN);
        fsys_close_t       fn_fclose  = (fsys_close_t)resolve_and_log(fn_dlsym, A1M2_SYM_FSYS_CLOSE);
        (void)resolve_and_log(fn_dlsym, "pthread_create");

        if (fn_get_on) {
            void *bmp = (void *)0;
            int r = fn_get_on(&bmp);
            puts_("  osd_on_bmp rc="); putnum(r); puts_(" bmp="); puthex64((u64)bmp); puts_("\n");
            if (r == 0 && bmp) {
                const a1m2_bmp_rect_t *rect = (const a1m2_bmp_rect_t *)0;
                u32 fmt = 0;
                int16_t rowpx = 0;
                u64 sz = 0, phys = 0;
                if (fn_rect)  fn_rect(bmp, &rect);
                if (fn_fmt)   fn_fmt(bmp, &fmt);
                if (fn_rowpx) fn_rowpx(bmp, &rowpx);
                if (fn_size)  fn_size(bmp, &sz);
                if (fn_phys)  fn_phys(bmp, &phys);
                puts_("  OSD_INFO w="); putnum(rect ? rect->width : 0);
                puts_(" h="); putnum(rect ? rect->height : 0);
                puts_(" fmt="); putnum((i64)fmt);
                puts_(" row_pixels="); putnum((i64)rowpx);
                puts_(" size="); putnum((i64)sz);
                puts_(" phys="); puthex64(phys);
                puts_("\n");
            }
        }

        if (fn_drives) {
            u32 mask = fn_drives();
            puts_("  FSYS_DRIVES mask="); puthex32(mask); puts_("\n");
        }

        if (fn_fopen && fn_fclose) {
            static const char *const wad_paths[] = {
                "A:/DOOM/FREEDOOM1.WAD",
                "A:/DOOM/DOOM1.WAD",
                "A:/FREEDOOM1.WAD",
                "A:/DOOM1.WAD",
                "B:/DOOM/FREEDOOM1.WAD",
                "B:/DOOM/DOOM1.WAD",
                "B:/FREEDOOM1.WAD",
                "B:/DOOM1.WAD",
            };
            for (u64 i = 0; i < sizeof(wad_paths) / sizeof(wad_paths[0]); i++) {
                void *h = (void *)0;
                int r = fn_fopen(wad_paths[i], &h, A1M2_FSYS_OPEN_RDONLY);
                if (r == 0 && h) {
                    puts_("  WAD_FOUND "); puts_(wad_paths[i]); puts_("\n");
                    fn_fclose(h);
                } else {
                    puts_("  wad_miss "); puts_(wad_paths[i]); puts_(" rc="); putnum(r); puts_("\n");
                }
            }
        }
    } else {
        puts_("  !! skipped dlsym probe because appFw.so guards did not pass\n");
    }

    /* POSIX read-only WAD fallback check */
    static const char *const posix_wads[] = {
        "/tmp_wbshd/freedoom1.wad",
        "/tmp_wbshd/doom1.wad",
        "/mnt/doom/freedoom1.wad",
        "/mnt/doom/doom1.wad",
    };
    for (u64 i = 0; i < sizeof(posix_wads) / sizeof(posix_wads[0]); i++) {
        i64 fd = sys_open(posix_wads[i], F_RDONLY, 0);
        if (fd >= 0) {
            puts_("  WAD_FOUND "); puts_(posix_wads[i]); puts_("\n");
            sys_close((int)fd);
        }
    }

    puts_("== summary\n");
    if (appfw_guards_ok && cave_zero_ok && libobj_guards_ok) {
        puts_("VERDICT DOOM_RECON_READY\n");
    } else {
        puts_("VERDICT DOOM_RECON_NOT_READY\n");
    }
    puts_("== done\n");
    sys_close(out_fd);
    out_fd = -1;
}

__attribute__((constructor)) static void doom_recon_ctor(void)
{
    run_recon();
}
