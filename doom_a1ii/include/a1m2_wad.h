/*
 * a1m2_wad.h — Read-Only PrFILE2 + POSIX WAD Loader Interface for Sony A1 II 4.00
 */

#pragma once
#ifndef A1M2_WAD_H
#define A1M2_WAD_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 if path begins with a PrFILE2 drive prefix (A:/ or B:/), else 0. */
int a1m2_wad_is_prfile_path(const char *path);

/* Strictly read-only existence check for a WAD file (PrFILE2 RDONLY or POSIX O_RDONLY). */
int a1m2_wad_probe_readonly(const char *path);

/*
 * Probe read-only in priority order:
 *   A:/DOOM/FREEDOOM1.WAD, A:/DOOM/DOOM1.WAD, A:/FREEDOOM1.WAD, A:/DOOM1.WAD,
 *   B:/DOOM/FREEDOOM1.WAD, B:/DOOM/DOOM1.WAD, B:/FREEDOOM1.WAD, B:/DOOM1.WAD,
 *   /tmp_wbshd/freedoom1.wad, /tmp_wbshd/doom1.wad
 * Returns 1 and writes NUL-terminated path to out_path on success, 0 if none found.
 */
int a1m2_wad_locate(char *out_path, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* A1M2_WAD_H */
