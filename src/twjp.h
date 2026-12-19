/* Two Worlds Epic Edition 日本語化 DLL 共通ヘッダ */
#pragma once
#include <windows.h>
#include <stdint.h>
#include "sigs.h"

/* ゲーム内の位置は固定値を持たず、起動時に .text をパターン検索して求める（sigs.h） */
extern uint32_t g_addr[S_COUNT];
#define A_LANPARSE    g_addr[S_LANPARSE]
#define A_FONTLOAD    g_addr[S_FONTLOAD]
#define A_GAMEALLOC   g_addr[S_GAMEALLOC]
#define A_HASHBUCKETS g_addr[S_HASHBUCKETS]
#define A_HASHCOUNT   g_addr[S_HASHCOUNT]
#define A_NEWNODE     g_addr[S_NEWNODE]
#define A_WRAPCHK     g_addr[S_WRAPCHK]

extern char g_dir[MAX_PATH];     /* ...\Two Worlds - Epic Edition\TwoWorlds_JP\ */
extern char g_gamedir[MAX_PATH]; /* ...\Two Worlds - Epic Edition\ */

void tw_wr(uint32_t a, const void *p, int n);
void tw_wr32(uint32_t a, uint32_t v);
uint8_t *read_all(const char *path, int *n);
void text_init(void);
const WCHAR *text_get(const char *key);   /* 訳（なければ 0） */
uint8_t *text_font(int *n);              /* 同梱フォント（TTF） */
void movsub_init(void);
void movsub_skip(void);
void movsub_on_device(void *dev, HWND w);
int iat_hook(HMODULE mod, const char *dll, const char *fn, void *nf, void **old);

#ifdef TWJP_TEST
void glog(const char *fmt, ...);
void test_init(void);
void test_on_device(void *dev);
void test_present(void *dev);
#else
#define glog(...) ((void)0)
#endif
