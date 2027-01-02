/* SPDX-License-Identifier: GPL-2.0-only
 * win98.c - what FFmpeg's libraries ask for and Windows 98 does not have */
#include <stddef.h>
#include <stdarg.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
/* no BCrypt; nothing here asks for random numbers */
long __stdcall BCryptOpenAlgorithmProvider(void *a, void *b, void *c, ULONG d) { return -1; }
long __stdcall BCryptGenRandom(void *a, void *b, ULONG c, ULONG d) { return -1; }
long __stdcall BCryptCloseAlgorithmProvider(void *a, ULONG b) { return -1; }
int __cdecl _vsnprintf(char *, size_t, const char *, va_list);
int __cdecl __ms_vsnprintf(char *b, size_t n, const char *f, va_list a) { return _vsnprintf(b, n, f, a); }
/* instead of libwinpthread */
struct ts32 { long sec, nsec; };
int __cdecl clock_gettime32(int id, struct ts32 *t) { DWORD k = GetTickCount(); t->sec = k / 1000; t->nsec = k % 1000 * 1000000; return 0; }
int __cdecl nanosleep32(const struct ts32 *t, struct ts32 *left) { Sleep(t->sec * 1000 + t->nsec / 1000000); return 0; }
int (__cdecl *_imp__clock_gettime32)(int, struct ts32 *) = clock_gettime32;
int (__cdecl *_imp__nanosleep32)(const struct ts32 *, struct ts32 *) = nanosleep32;
