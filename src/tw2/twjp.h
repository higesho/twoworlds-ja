/* Two Worlds II 日本語化 DLL 共通ヘッダ */
#pragma once
#include <windows.h>
#include <stdint.h>


extern char g_dir[MAX_PATH];     /* ...\Two Worlds II\TwoWorlds2_JP\ */
extern char g_gamedir[MAX_PATH]; /* ...\Two Worlds II\ */

void tw_wr(uint32_t a, const void *p, int n);
void tw_wr32(uint32_t a, uint32_t v);
uint8_t *read_all(const char *path, int *n);
void fsredir_init(void);
#define TWJP_CACHEVER 2   /* cache の作り方を変えたら上げる */
int iat_hook(HMODULE mod, const char *dll, const char *fn, void *nf, void **old);

#ifdef TWJP_TEST
void glog(const char *fmt, ...);
void test_init(void);
void test_on_device(void *dev);
void test_present(void *dev);
#else
#define glog(...) ((void)0)
#endif
