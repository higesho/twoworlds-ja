/* Two Worlds Epic Edition（Steam/GOG 1.7）日本語化 DLL（winmm.dll の代理）
 *  ゲームのファイルは書き換えない。DLL を消せば英語に戻る。
 */
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#define TWJP_SIGS_TABLE
#include "twjp.h"
#include "minhook/include/MinHook.h"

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

/* ---- D3D9 ---- */
typedef void *(WINAPI *Direct3DCreate9_t)(UINT);
static Direct3DCreate9_t o_Direct3DCreate9;
typedef HRESULT(WINAPI *CreateDevice_t)(void *self, UINT, int, HWND, DWORD, void *pp, void **dev);
static CreateDevice_t o_CreateDevice;
static void *g_dev;

static HRESULT WINAPI h_CreateDevice(void *self, UINT ad, int type, HWND w, DWORD fl, void *pp, void **dev)
{
    HRESULT r = o_CreateDevice(self, ad, type, w, fl, pp, dev);
    glog("CreateDevice r=%08x dev=%p", r, dev ? *dev : 0);
    if (r >= 0 && dev && *dev) {
        g_dev = *dev;
        if (!w && pp) w = ((D3DPRESENT_PARAMETERS *)pp)->hDeviceWindow;
        movsub_on_device(*dev, w);
#ifdef TWJP_TEST
        test_on_device(*dev);
#endif
    }
    return r;
}

static void *WINAPI h_Direct3DCreate9(UINT v)
{
    void *d = o_Direct3DCreate9(v);
    static int done;
    if (d && !done) {
        void **vt = *(void ***)d;
        done = 1;
        if (MH_CreateHook(vt[16], h_CreateDevice, (void **)&o_CreateDevice) == MH_OK) MH_EnableHook(vt[16]);
    }
    return d;
}

/* ---- 検索式の位置決め ---- */
uint32_t g_addr[S_COUNT];
static uint32_t g_text_lo, g_text_hi;

/* "8b 54 ?? ..." を .text から探す。一致がちょうど 1 か所なら種類に応じた位置、なければ 0 */
static uint32_t sig_find(const Sig *g)
{
    uint8_t b[160], m[160]; int n = 0, hits = 0, k = -1, i; const char *p = g->pat; uint32_t a, hit = 0, r;
    while (*p && n < 160) {
        if (*p == ' ') { p++; continue; }
        if (p[0] == '?') { b[n] = 0; m[n++] = 0; p += 2; continue; }
        { char h[3]; h[0] = p[0]; h[1] = p[1]; h[2] = 0; b[n] = (uint8_t)strtoul(h, 0, 16); m[n++] = 1; p += 2; }
    }
    for (i = 0; i < n; i++) if (m[i]) { k = i; break; }
    if (k < 0) return 0;
    for (a = g_text_lo; a + n <= g_text_hi; a++) {
        const uint8_t *c = (const uint8_t *)a;
        if (c[k] != b[k]) continue;
        for (i = 0; i < n; i++) if (m[i] && c[i] != b[i]) break;
        if (i < n) continue;
        if (++hits > 1) break;
        hit = a;
    }
    if (hits != 1) { glog("sig %s: %d hits", g->name, hits); return 0; }
    r = hit + g->off;
    if (g->kind == 1) return *(uint32_t *)r;
    if (g->kind == 2) {
        if (*(uint8_t *)r != 0xe8) return 0;
        r = r + 5 + *(int32_t *)(r + 1);
        return (r >= g_text_lo && r < g_text_hi) ? r : 0;
    }
    return r;
}

/* 必要な位置をすべて求める。1 つでも見つからなければ 0（パッチを入れない） */
static int resolve(void)
{
    HMODULE exe = GetModuleHandleA(0);
    IMAGE_NT_HEADERS *h = (IMAGE_NT_HEADERS *)((char *)exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(h);
    int i, ok = 1;
    for (i = 0; i < h->FileHeader.NumberOfSections; i++)
        if (!strncmp((char *)sec[i].Name, ".text", 8)) { g_text_lo = (uint32_t)exe + sec[i].VirtualAddress; g_text_hi = g_text_lo + sec[i].Misc.VirtualSize; }
    if (!g_text_lo) return 0;
    for (i = 0; i < S_COUNT; i++) {
        g_addr[i] = sig_find(&g_sigs[i]);
        glog("sig %-11s %08x", g_sigs[i].name, g_addr[i]);
        if (!g_addr[i]) ok = 0;
    }
    return ok;
}

static void init(void)
{
    char *p;
    HMODULE exe = GetModuleHandleA(0);
    GetModuleFileNameA(exe, g_gamedir, MAX_PATH);
    p = strrchr(g_gamedir, '\\'); if (p) p[1] = 0;
    sprintf(g_dir, "%sTwoWorlds_JP\\", g_gamedir);
#ifdef TWJP_TEST
    InitializeCriticalSection(&g_logcs);
    glog("twjp test start");
#endif
    if (!resolve()) { glog("not Two Worlds 1.7, patch disabled"); return; }
    MH_Initialize();
    text_init();
    movsub_init();
    iat_hook(exe, "d3d9.dll", "Direct3DCreate9", h_Direct3DCreate9, (void **)&o_Direct3DCreate9);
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
