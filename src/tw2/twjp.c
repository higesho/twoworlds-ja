/* Two Worlds II（Steam 2.08）日本語化 DLL（winmm.dll の代理）
 *  ゲームのファイルは書き換えない。DLL を消せば英語に戻る。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "twjp.h"
#include "../minhook/include/MinHook.h"

void proxy_init(void);

char g_dir[MAX_PATH];
char g_gamedir[MAX_PATH];

#ifdef TWJP_TEST
static FILE *g_log;
static CRITICAL_SECTION g_logcs;
void glog(const char *fmt, ...)
{
    va_list ap;
    EnterCriticalSection(&g_logcs);
    if (!g_log) {
        char p[MAX_PATH]; sprintf(p, "%stwjp.log", g_dir);
        g_log = fopen(p, "w");
    }
    if (g_log) {
        va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
        fputc('\n', g_log); fflush(g_log);
    }
    LeaveCriticalSection(&g_logcs);
}
#endif

void tw_wr(uint32_t a, const void *p, int n)
{
    DWORD old;
    VirtualProtect((void *)a, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void *)a, p, n);
    VirtualProtect((void *)a, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)a, n);
}
void tw_wr32(uint32_t a, uint32_t v) { tw_wr(a, &v, 4); }

uint8_t *read_all(const char *path, int *n)
{
    FILE *f = fopen(path, "rb"); long sz; uint8_t *b;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc(sz + 2); fread(b, 1, sz, f); b[sz] = 0; b[sz + 1] = 0; fclose(f);
    if (n) *n = sz;
    return b;
}

/* exe の IAT を書き換える */
int iat_hook(HMODULE mod, const char *dll, const char *fn, void *nf, void **old)
{
    uint8_t *b = (uint8_t *)mod;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(b + dd.VirtualAddress);
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA *ot, *t;
        if (_stricmp((char *)(b + d->Name), dll)) continue;
        ot = (IMAGE_THUNK_DATA *)(b + d->OriginalFirstThunk);
        t = (IMAGE_THUNK_DATA *)(b + d->FirstThunk);
        for (; ot->u1.AddressOfData; ot++, t++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            if (IMAGE_SNAP_BY_ORDINAL(ot->u1.Ordinal)) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(b + ot->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, fn)) continue;
            if (old) *old = (void *)t->u1.Function;
            tw_wr32((uint32_t)&t->u1.Function, (uint32_t)nf);
            return 1;
        }
    }
    return 0;
}

static void init(void)
{
    char *p;
    HMODULE exe = GetModuleHandleA(0);
    GetModuleFileNameA(exe, g_gamedir, MAX_PATH);
    p = strrchr(g_gamedir, '\\'); if (p) p[1] = 0;
    sprintf(g_dir, "%sTwoWorlds2_JP\\", g_gamedir);
#ifdef TWJP_TEST
    InitializeCriticalSection(&g_logcs);
    glog("twjp test start base=%p", GetModuleHandleA(0));
#endif
    MH_Initialize();
    fsredir_init();
#ifdef TWJP_TEST
    test_init();
#endif
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID x)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        proxy_init();
        init();
    }
    return TRUE;
}
