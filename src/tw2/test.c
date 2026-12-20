/* テスト版だけの機能（TWJP_TEST）
 *  - ウィンドウ名を「TWJP-TEST <pid>」にする
 *  - TwoWorlds2_JP\cmd.txt のコマンドを実行する（shot 名前 / key VK / click x y / ...）
 *  - Present でバックバッファを BMP に保存する
 */
#ifdef TWJP_TEST
#include <windows.h>
#include <stdio.h>
#include <intrin.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <d3d9.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <shlwapi.h>
#include "twjp.h"
#include "../minhook/include/MinHook.h"

HWND g_hwnd;
static int g_nointro;
static char g_title[64];
static volatile LONG g_shot_req;
static char g_shot_name[MAX_PATH];

typedef HWND(WINAPI *CWEW_t)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef HWND(WINAPI *CWEA_t)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CWEW_t o_CWEW; static CWEA_t o_CWEA;
typedef BOOL(WINAPI *SWTA_t)(HWND, LPCSTR);
static SWTA_t o_SWTA;

static HWND WINAPI h_CWEW(DWORD ex, LPCWSTR cls, LPCWSTR name, DWORD st, int x, int y, int w, int h, HWND par, HMENU m, HINSTANCE hi, LPVOID p)
{
    WCHAR t[64];
    HWND r;
    MultiByteToWideChar(CP_ACP, 0, g_title, -1, t, 64);
    r = o_CWEW(ex, cls, (!par) ? t : name, st, x, y, w, h, par, m, hi, p);
    glog("CreateWindowExW %p par=%p", r, par);
    if (!par && !g_hwnd) g_hwnd = r;
    return r;
}
static HWND WINAPI h_CWEA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD st, int x, int y, int w, int h, HWND par, HMENU m, HINSTANCE hi, LPVOID p)
{
    HWND r = o_CWEA(ex, cls, (!par) ? g_title : name, st, x, y, w, h, par, m, hi, p);
    glog("CreateWindowExA %p par=%p cls=%s", r, par, HIWORD(cls) ? cls : "#");
    if (!par && !g_hwnd) g_hwnd = r;
    return r;
}
static BOOL WINAPI h_SWTA(HWND w, LPCSTR s) { return o_SWTA(w, g_title); }

/* ユーザーの作業を邪魔しない: 前面化・カーソル操作を止める */
static BOOL WINAPI h_SetForegroundWindow(HWND w) { return TRUE; }
static HWND WINAPI h_GetForegroundWindow(void) { return g_hwnd; }
static HWND WINAPI h_GetActiveWindow(void) { return g_hwnd; }
static BOOL WINAPI h_ClipCursor(const RECT *r) { return TRUE; }
static BOOL WINAPI h_SetCursorPos(int x, int y) { return TRUE; }
typedef BOOL(WINAPI *SWP_t)(HWND, HWND, int, int, int, int, UINT);
static SWP_t o_SWP;
static BOOL WINAPI h_SWP(HWND w, HWND after, int x, int y, int cx, int cy, UINT fl)
{
    if (after == HWND_TOPMOST || after == HWND_TOP) after = HWND_NOTOPMOST;
    return o_SWP(w, after, x, y, cx, cy, fl | SWP_NOACTIVATE);
}
typedef BOOL(WINAPI *SW_t)(HWND, int);
static SW_t o_SW;
static BOOL WINAPI h_SW(HWND w, int c)
{
    if (c == SW_SHOW || c == SW_SHOWNORMAL || c == SW_SHOWDEFAULT || c == SW_RESTORE) c = SW_SHOWNOACTIVATE;
    return o_SW(w, c);
}

/* テストだけ: Steam のインストールスクリプト（HKLM）を走らせていない環境用に、
   HKLM\SOFTWARE\Reality Pump\TwoWorlds を HKCU\Software\Reality Pump\TwoWorlds_TESTHKLM へ向ける */
typedef LONG(WINAPI *ROKA_t)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
static ROKA_t o_ROKA;
static LONG WINAPI h_ROKA(HKEY k, LPCSTR sub, DWORD o, REGSAM sam, PHKEY r)
{
    if (k == HKEY_LOCAL_MACHINE && sub && !_strnicmp(sub, "SOFTWARE\\Reality Pump\\TwoWorlds", 31)) {
        char nk[512];
        sprintf(nk, "Software\\Reality Pump\\TwoWorlds_TESTHKLM%s", sub + 31);
        return o_ROKA(HKEY_CURRENT_USER, nk, o, sam, r);
    }
    return o_ROKA(k, sub, o, sam, r);
}

/* テストだけ: PhysX 2.7.0 のシステム版が入っていない環境用に、ゲームフォルダの PhysXCore.dll を読ませる */
typedef HMODULE(WINAPI *LLA_t)(LPCSTR);
static LLA_t o_LLA;
static HMODULE WINAPI h_LLA(LPCSTR n)
{
    const char *b = n ? strrchr(n, '\\') : 0;
    if (b && (!_stricmp(b + 1, "PhysXCore.dll") || !_stricmp(b + 1, "PhysXCooking.dll"))) {
        char p[MAX_PATH];
        sprintf(p, "%s%s", g_gamedir, b + 1);
        if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) { glog("physx redirect %s", n); return o_LLA(p); }
    }
    return o_LLA(n);
}

/* ---- 撮影 ---- */
static void save_bmp(const char *path, int w, int h, const uint8_t *bits, int pitch)
{
    FILE *f = fopen(path, "wb");
    BITMAPFILEHEADER fh = {0}; BITMAPINFOHEADER ih = {0}; int y;
    if (!f) return;
    fh.bfType = 0x4d42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + w * h * 4;
    ih.biSize = sizeof ih; ih.biWidth = w; ih.biHeight = -h; ih.biPlanes = 1; ih.biBitCount = 32;
    fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
    for (y = 0; y < h; y++) fwrite(bits + y * pitch, 4, w, f);
    fclose(f);
}

static void do_shot(IDirect3DDevice9 *dev)
{
    IDirect3DSurface9 *bb = 0, *sys = 0; D3DSURFACE_DESC d; D3DLOCKED_RECT lr;
    if (FAILED(dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    bb->lpVtbl->GetDesc(bb, &d);
    if (SUCCEEDED(dev->lpVtbl->CreateOffscreenPlainSurface(dev, d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, 0))) {
        HRESULT hr = dev->lpVtbl->GetRenderTargetData(dev, bb, sys);
        if (FAILED(hr)) {
            /* 直接読めないときは、普通の描画先に写してから読む */
            IDirect3DSurface9 *rt = 0;
            glog("shot: GetRenderTargetData %08x fmt=%d usage=%x pool=%d, via StretchRect", hr, d.Format, d.Usage, d.Pool);
            if (SUCCEEDED(dev->lpVtbl->CreateRenderTarget(dev, d.Width, d.Height, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, 0))) {
                if (SUCCEEDED(dev->lpVtbl->StretchRect(dev, bb, 0, rt, 0, D3DTEXF_NONE))) {
                    sys->lpVtbl->Release(sys); sys = 0;
                    if (SUCCEEDED(dev->lpVtbl->CreateOffscreenPlainSurface(dev, d.Width, d.Height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, 0)))
                        hr = dev->lpVtbl->GetRenderTargetData(dev, rt, sys);
                }
                rt->lpVtbl->Release(rt);
            }
        }
        if (sys && SUCCEEDED(hr) &&
            SUCCEEDED(sys->lpVtbl->LockRect(sys, &lr, 0, D3DLOCK_READONLY))) {
            save_bmp(g_shot_name, d.Width, d.Height, (uint8_t *)lr.pBits, lr.Pitch);
            sys->lpVtbl->UnlockRect(sys);
            glog("shot %s %dx%d fmt=%d", g_shot_name, d.Width, d.Height, d.Format);
        } else glog("shot: GetRenderTargetData failed (ms=%d)", d.MultiSampleType);
        if (sys) sys->lpVtbl->Release(sys);
    }
    bb->lpVtbl->Release(bb);
}

volatile LONG g_frames;
/* Present は movsub.c がフックし、字幕を描いたあとここを呼ぶ */
void test_present(void *dv)
{
    IDirect3DDevice9 *d = (IDirect3DDevice9 *)dv;
    InterlockedIncrement(&g_frames);
    if (g_shot_req) { do_shot(d); g_shot_req = 0; }
}

void test_on_device(void *dev) { (void)dev; }

/* ---- 入力 ---- */
static void post_key(int vk)
{
    UINT sc = MapVirtualKeyA(vk, 0);
    PostMessageA(g_hwnd, WM_KEYDOWN, vk, 1 | (sc << 16));
    Sleep(60);
    PostMessageA(g_hwnd, WM_KEYUP, vk, 1 | (sc << 16) | 0xC0000000);
}

/* ---- DirectInput 注入 ---- */
static volatile int g_kdown[256];        /* DIK -> 押下の残りフレーム */
static volatile int g_mx = 640, g_my = 360, g_mbtn[3];
typedef struct { DWORD ofs, data; } Ev;
static Ev g_kq[256]; static volatile LONG g_kqn;
static Ev g_mq[256]; static volatile LONG g_mqn;
static CRITICAL_SECTION g_qcs;
static void qpush(Ev *q, volatile LONG *n, DWORD ofs, DWORD data)
{
    EnterCriticalSection(&g_qcs);
    if (*n < 256) { q[*n].ofs = ofs; q[*n].data = data; (*n)++; }
    LeaveCriticalSection(&g_qcs);
}
typedef HRESULT(WINAPI *GDS_t)(IDirectInputDevice8A *, DWORD, LPVOID);
typedef HRESULT(WINAPI *GDD_t)(IDirectInputDevice8A *, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
static GDS_t o_GDS, o_GDS_k; static GDD_t o_GDD, o_GDD_k; static void *g_gds_fn, *g_gdd_fn;
static volatile LONG g_pdx, g_pdy; static int g_hold = 150;
static IDirectInputDevice8A *g_kbd, *g_mouse;
static volatile LONG g_gdd_n, g_seq;
static HRESULT WINAPI h_GDS(IDirectInputDevice8A *d, DWORD n, LPVOID p)
{
    HRESULT r = ((*(void ***)d)[9] == g_gds_fn ? o_GDS : o_GDS_k)(d, n, p);
    { static volatile LONG c; if (InterlockedIncrement(&c) % 2000 == 1) glog("GDS calls=%ld n=%lu mouse=%d r=%08x ret=%p", c, n, d == g_mouse, r, _ReturnAddress()); }
    if (n == 256) { static int once; if (!once++) glog("GDS kbd first ret=%p", _ReturnAddress()); }
    if (n == 256) {
        int i; uint8_t *k = (uint8_t *)p;
        if (FAILED(r)) { memset(p, 0, n); r = DI_OK; }
        for (i = 0; i < 256; i++) if (g_kdown[i]) k[i] = 0x80;
    } else if (n == sizeof(DIMOUSESTATE) || n == sizeof(DIMOUSESTATE2)) {
        DIMOUSESTATE *m = (DIMOUSESTATE *)p;
        if (FAILED(r)) { memset(p, 0, n); r = DI_OK; }
        m->lX = InterlockedExchange(&g_pdx, 0); m->lY = InterlockedExchange(&g_pdy, 0);
        if (g_mbtn[0]) { static DWORD lt; m->rgbButtons[0] = 0x80; if (GetTickCount() - lt > 500) { lt = GetTickCount(); glog("GDS btn0 down seen ret=%p", _ReturnAddress()); } }
        if (g_mbtn[1]) m->rgbButtons[1] = 0x80;
    }
    return r;
}
static HRESULT WINAPI h_GDD(IDirectInputDevice8A *d, DWORD sz, LPDIDEVICEOBJECTDATA od, LPDWORD in, DWORD fl)
{
    HRESULT r = ((*(void ***)d)[10] == g_gdd_fn ? o_GDD : o_GDD_k)(d, sz, od, in, fl);
    Ev *q = 0; volatile LONG *qn = 0;
    if (InterlockedIncrement(&g_gdd_n) % 2000 == 1) glog("GDD calls=%ld r=%08x ret=%p dev=%p kbd=%p", g_gdd_n, r, _ReturnAddress(), d, g_kbd);
    { static HRESULT lastk = 12345, lastm = 12345; HRESULT *pl = d == g_kbd ? &lastk : &lastm; if (r != *pl) { *pl = r; glog("GDD %s r=%08x in=%lu", d == g_kbd ? "kbd" : "mouse", r, in ? *in : 0); } }
    if (d == g_mouse && in && *in && !(fl & DIGDD_PEEK)) { DIDEVICEOBJECTDATA *e = od; if (e) glog("GDD mouse real n=%lu ofs=%lu", *in, e->dwOfs); }
    if (d == g_kbd) { q = g_kq; qn = &g_kqn; }
    else if (d == g_mouse) { q = g_mq; qn = &g_mqn; }
    if (FAILED(r) && in) { *in = 0; r = DI_OK; }
    if (d == g_mouse && od && in) { DWORD i; for (i = 0; i < *in; ) { DIDEVICEOBJECTDATA *e = (DIDEVICEOBJECTDATA *)((char *)od + i * sz);
        if (e->dwOfs == DIMOFS_X || e->dwOfs == DIMOFS_Y || e->dwOfs == DIMOFS_Z) { memmove(e, (char *)e + sz, (*in - i - 1) * sz); (*in)--; } else i++; } }
    if (q && od && in && !(fl & DIGDD_PEEK)) {
        EnterCriticalSection(&g_qcs);
        if (*qn) {
            DWORD cap = 0, i; LONG k = 0;
            /* 呼び出し側のバッファの空きに入れる（in は呼び出し時の容量だったはず。足りなければ次回） */
            cap = 32;
            for (i = *in; i < cap && k < *qn; i++, k++) {
                DIDEVICEOBJECTDATA *e = (DIDEVICEOBJECTDATA *)((char *)od + i * sz);
                memset(e, 0, sz); e->dwOfs = q[k].ofs; e->dwData = q[k].data; e->dwTimeStamp = GetTickCount(); e->dwSequence = 0x10000000 + (DWORD)InterlockedIncrement(&g_seq);
            }
            *in = i;
            if (d == g_mouse) glog("GDD mouse inject n=%lu", i);
            memmove(q, q + k, (*qn - k) * sizeof(Ev)); *qn -= k;
        }
        LeaveCriticalSection(&g_qcs);
    }
    return r;
}
typedef HRESULT(WINAPI *SCL_t)(IDirectInputDevice8A *, HWND, DWORD);
static SCL_t o_SCL;
static HRESULT WINAPI h_SCL(IDirectInputDevice8A *d, HWND h, DWORD fl)
{
    glog("DI SetCooperativeLevel %08x -> background/nonexclusive", fl);
    return o_SCL(d, h, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
}
typedef HRESULT(WINAPI *DICD_t)(IDirectInput8A *, REFGUID, LPDIRECTINPUTDEVICE8A *, LPUNKNOWN);
static DICD_t o_DICD;
static HRESULT WINAPI h_DICD(IDirectInput8A *self, REFGUID g, LPDIRECTINPUTDEVICE8A *dev, LPUNKNOWN u)
{
    HRESULT r = o_DICD(self, g, dev, u);
    if (SUCCEEDED(r) && dev && *dev) {
        void **vt = *(void ***)*dev;
        if (IsEqualGUID(g, &GUID_SysKeyboard)) g_kbd = *dev;
        if (IsEqualGUID(g, &GUID_SysMouse)) g_mouse = *dev;
        glog("DI CreateDevice kbd=%d mouse=%d dev=%p vt=%p gds=%p gdd=%p", g_kbd == *dev, g_mouse == *dev, *dev, vt, vt[9], vt[10]);
        if (o_GDS && !o_GDS_k && vt[9] != g_gds_fn) {
            int a = MH_CreateHook(vt[9], h_GDS, (void **)&o_GDS_k), b = MH_EnableHook(vt[9]);
            int c = MH_CreateHook(vt[10], h_GDD, (void **)&o_GDD_k), e = MH_EnableHook(vt[10]);
            glog("DI hook second vtable %d %d %d %d", a, b, c, e);
        }
        if (!o_GDS) {
            g_gds_fn = vt[9]; g_gdd_fn = vt[10];
            int r9 = MH_CreateHook(vt[9], h_GDS, (void **)&o_GDS), e9 = MH_EnableHook(vt[9]);
            glog("DI hook GDS %p create=%d enable=%d", vt[9], r9, e9);
            if (MH_CreateHook(vt[10], h_GDD, (void **)&o_GDD) == MH_OK) MH_EnableHook(vt[10]);
            if (MH_CreateHook(vt[13], h_SCL, (void **)&o_SCL) == MH_OK) MH_EnableHook(vt[13]);
        }
    }
    return r;
}
typedef HRESULT(WINAPI *DI8C_t)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
static DI8C_t o_DI8C;
static HRESULT WINAPI h_DI8C(HINSTANCE h, DWORD v, REFIID id, LPVOID *out, LPUNKNOWN u)
{
    HRESULT r = o_DI8C(h, v, id, out, u);
    if (SUCCEEDED(r) && out && *out && !o_DICD) {
        void **vt = **(void ****)out;
        if (MH_CreateHook(vt[3], h_DICD, (void **)&o_DICD) == MH_OK) MH_EnableHook(vt[3]);
    }
    return r;
}
static BOOL WINAPI h_GetCursorPos(LPPOINT p)
{
    POINT q = { g_mx, g_my };
    ClientToScreen(g_hwnd, &q);
    *p = q;
    return TRUE;
}
static volatile LONG g_gks_n;
static BOOL WINAPI h_GetKeyboardState(PBYTE k)
{
    int vk;
    memset(k, 0, 256);
    if (InterlockedIncrement(&g_gks_n) % 2000 == 1) glog("GetKeyboardState calls=%ld", g_gks_n);
    if (g_mbtn[0]) k[VK_LBUTTON] = 0x80;
    if (g_mbtn[1]) k[VK_RBUTTON] = 0x80;
    for (vk = 8; vk < 256; vk++) { UINT sc = MapVirtualKeyA(vk, 0); if (sc && sc < 256 && g_kdown[sc]) k[vk] = 0x80; }
    return TRUE;
}
static SHORT WINAPI h_GetAsyncKeyState(int vk)
{
    if (vk == VK_LBUTTON) return g_mbtn[0] ? (SHORT)0x8000 : 0;
    if (vk == VK_RBUTTON) return g_mbtn[1] ? (SHORT)0x8000 : 0;
    { UINT sc = MapVirtualKeyA(vk, 0); if (sc && sc < 256 && g_kdown[sc]) return (SHORT)0x8000; }
    return 0;
}

typedef HANDLE(WINAPI *CFA_t)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static CFA_t o_CFA;
static HANDLE WINAPI h_CFA(LPCSTR n, DWORD a, DWORD sh, LPSECURITY_ATTRIBUTES sa, DWORD cd, DWORD fl, HANDLE t)
{
    HANDLE h;
    DWORD e;
    if (g_nointro && n && StrStrIA(n, "\\Video\\intro")) { glog("nointro %s", n); SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    h = o_CFA(n, a, sh, sa, cd, fl, t);
    e = GetLastError();
    if (n && !strstr(n, "TwoWorlds2_JP")) glog("CreateFileA %s -> %p", n, h);
    SetLastError(e);
    return h;
}

static void di_key(int dik, int ms)
{
    g_kdown[dik] = 1; qpush(g_kq, &g_kqn, dik, 0x80);
    Sleep(ms);
    g_kdown[dik] = 0; qpush(g_kq, &g_kqn, dik, 0);
}
static void mouse_move(int x, int y)
{
    /* DirectInput の相対移動で動かす：いったん左上へ寄せてから目標へ */
    g_pdx = -4000; g_pdy = -4000;
    Sleep(100);
    g_pdx = x; g_pdy = y;
    Sleep(100);
    g_mx = x; g_my = y;
    PostMessageA(g_hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
}
static void mouse_click(int x, int y, int b)
{
    UINT dn = b ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, up = b ? WM_RBUTTONUP : WM_LBUTTONUP;
    mouse_move(x, y); Sleep(150);
    g_mbtn[b] = 1;
    PostMessageA(g_hwnd, dn, b ? MK_RBUTTON : MK_LBUTTON, MAKELPARAM(x, y));
    Sleep(g_hold);
    g_mbtn[b] = 0;
    PostMessageA(g_hwnd, up, 0, MAKELPARAM(x, y));
    Sleep(100);
}

/* ---- コマンド ---- */
static void run_cmd(char *line)
{
    char a[MAX_PATH]; int x, y;
    if (sscanf(line, "shot %259s", a) == 1) {
        sprintf(g_shot_name, "%scapture\\%s.bmp", g_dir, a);
        g_shot_req = 1;
        { int i; for (i = 0; i < 200 && g_shot_req; i++) Sleep(10); }
    } else if (!strncmp(line, "activate", 8)) {
        /* 前面には出さず、ゲームにだけ「アクティブになった」と知らせる */
        SendMessageA(g_hwnd, WM_ACTIVATEAPP, TRUE, 0);
        SendMessageA(g_hwnd, WM_NCACTIVATE, TRUE, 0);
        SendMessageA(g_hwnd, WM_ACTIVATE, WA_ACTIVE, 0);
        SendMessageA(g_hwnd, WM_SETFOCUS, 0, 0);
    } else if (sscanf(line, "vk %i", &x) == 1) {
        post_key(x);
    } else if (sscanf(line, "key %i %d", &x, &y) == 2) {
        di_key(x, y);
    } else if (sscanf(line, "key %i", &x) == 1) {
        di_key(x, 120);
    } else if (sscanf(line, "click %d %d", &x, &y) == 2) {
        mouse_click(x, y, 0);
    } else if (sscanf(line, "rclick %d %d", &x, &y) == 2) {
        mouse_click(x, y, 1);
    } else if (sscanf(line, "move %d %d", &x, &y) == 2) {
        mouse_move(x, y);
    } else if (sscanf(line, "type %259[^\n]", a) == 1) {
        int i; for (i = 0; a[i]; i++) { PostMessageA(g_hwnd, WM_CHAR, (uint8_t)a[i], 1); Sleep(30); }
    } else if (sscanf(line, "peek %x", (unsigned *)&x) == 1) {
        glog("peek %08x = %08x", x, *(uint32_t *)(uintptr_t)x);
    } else if (sscanf(line, "press %d", &x) == 1) {
        g_mbtn[0] = x;
    } else if (sscanf(line, "hold %d", &x) == 1) {
        g_hold = x;
    } else if (sscanf(line, "sleep %d", &x) == 1) {
        Sleep(x);
    }
    glog("cmd: %s", line);
}

static DWORD WINAPI cmd_thread(LPVOID p)
{
    char path[MAX_PATH], done[MAX_PATH];
    sprintf(path, "%scmd.txt", g_dir);
    sprintf(done, "%scmd.done", g_dir);
    for (;;) {
        FILE *f = fopen(path, "r");
        if (f) {
            char line[1024];
            while (fgets(line, sizeof line, f)) {
                char *e = line + strlen(line);
                while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
                if (line[0]) run_cmd(line);
            }
            fclose(f);
            DeleteFileA(path);
            { FILE *g = fopen(done, "w"); if (g) { fprintf(g, "%ld\n", g_frames); fclose(g); } }
        }
        Sleep(50);
    }
    return 0;
}


/* ---- 調査用: 固定 RVA のフック（2.08 専用、テストだけ） ---- */
#define RVA(va) ((uint32_t)GetModuleHandleA(0) + ((va) - 0x400000))
typedef int(__fastcall *FontLoad_t)(void *self, void *edx, const char *path, int fl);
static FontLoad_t o_FontLoad;
static int __fastcall h_FontLoad(void *self, void *edx, const char *path, int fl)
{
    int r = o_FontLoad(self, edx, path, fl);
    glog("FontLoad %s fl=%d -> %d", path ? path : "(null)", fl, r);
    return r;
}
typedef int(WINAPI *WCMB_t)(UINT, DWORD, LPCWSTR, int, LPSTR, int, LPCSTR, LPBOOL);
static WCMB_t o_WCMB;
static int WINAPI h_WCMB(UINT cp, DWORD fl, LPCWSTR w, int n, LPSTR o, int on, LPCSTR dc, LPBOOL ud)
{
    int r = o_WCMB(cp, fl, w, n, o, on, dc, ud);
    if (w && o && on) { int i, hi = 0; for (i = 0; (n < 0 ? w[i] : i < n) && i < 64; i++) if (w[i] >= 0x3000) hi = 1;
        if (hi) glog("WCMB cp=%u -> %.40s", cp, o); }
    return r;
}

typedef HANDLE(WINAPI *FFFA_t)(LPCSTR, LPWIN32_FIND_DATAA);
static FFFA_t o_FFFA;
static HANDLE g_vidfind;
typedef BOOL(WINAPI *FNFA_t)(HANDLE, LPWIN32_FIND_DATAA);
static FNFA_t o_FNFA;
static int is_intro(const char *f) { return !_strnicmp(f, "intro", 5); }
static HANDLE WINAPI h_FFFA(LPCSTR n, LPWIN32_FIND_DATAA fd)
{
    HANDLE h = o_FFFA(n, fd); DWORD e = GetLastError();
    glog("FindFirstFileA %s -> %s", n, h != INVALID_HANDLE_VALUE ? fd->cFileName : "-");
    if (g_nointro && h != INVALID_HANDLE_VALUE && StrStrIA(n, "\\Video\\*")) {
        g_vidfind = h;
        while (is_intro(fd->cFileName)) if (!o_FNFA(h, fd)) break;
    }
    SetLastError(e); return h;
}
static BOOL WINAPI h_FNFA(HANDLE h, LPWIN32_FIND_DATAA fd)
{
    BOOL r = o_FNFA(h, fd);
    if (h == g_vidfind) while (r && is_intro(fd->cFileName)) { glog("nointro hide %s", fd->cFileName); r = o_FNFA(h, fd); }
    return r;
}
typedef DWORD(WINAPI *GFAA_t)(LPCSTR);
static GFAA_t o_GFAA;
static DWORD WINAPI h_GFAA(LPCSTR n)
{
    DWORD r = o_GFAA(n), e = GetLastError();
    glog("GetFileAttributesA %s -> %x", n, r);
    SetLastError(e); return r;
}
static void probe_init(void)
{
    iat_hook(GetModuleHandleA(0), "kernel32.dll", "FindFirstFileA", h_FFFA, (void **)&o_FFFA);
    iat_hook(GetModuleHandleA(0), "kernel32.dll", "FindNextFileA", h_FNFA, (void **)&o_FNFA);
    iat_hook(GetModuleHandleA(0), "kernel32.dll", "GetFileAttributesA", h_GFAA, (void **)&o_GFAA);
    if (GetFileAttributesA("L:\\nonexist") == 0) return;
    if (MH_CreateHook((void *)RVA(0x9ce810), h_FontLoad, (void **)&o_FontLoad) == MH_OK) MH_EnableHook((void *)RVA(0x9ce810));
    iat_hook(GetModuleHandleA(0), "kernel32.dll", "WideCharToMultiByte", h_WCMB, (void **)&o_WCMB);
}

/* ---- D3D9（テストだけ: 撮影のため Present をフック） ---- */
typedef void *(WINAPI *Direct3DCreate9_t)(UINT);
static Direct3DCreate9_t o_Direct3DCreate9;
typedef HRESULT(WINAPI *CreateDevice_t)(void *self, UINT, int, HWND, DWORD, void *pp, void **dev);
static CreateDevice_t o_CreateDevice;
typedef HRESULT(WINAPI *Present_t)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);
static Present_t o_Present;
static HRESULT WINAPI h_Present(IDirect3DDevice9 *d, const RECT *a, const RECT *b, HWND w, const RGNDATA *r)
{
    test_present(d);
    return o_Present(d, a, b, w, r);
}
static HRESULT WINAPI h_CreateDevice(void *self, UINT ad, int type, HWND w, DWORD fl, void *pp, void **dev)
{
    HRESULT r = o_CreateDevice(self, ad, type, w, fl, pp, dev);
    static int done;
    glog("CreateDevice r=%08x", r);
    if (r >= 0 && dev && *dev && !done) {
        void **vt = **(void ****)dev;
        done = 1;
        if (MH_CreateHook(vt[17], h_Present, (void **)&o_Present) == MH_OK) MH_EnableHook(vt[17]);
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

/* テストだけ: 1280x720 のウィンドウで動かす（裏で全画面だとデバイスが失われる） */
typedef LONG(WINAPI *RQVEA_t)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
static RQVEA_t o_RQVEA;
static LONG WINAPI h_RQVEA(HKEY k, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD cb)
{
    if (name && data && cb && *cb >= 4 && (!_stricmp(name, "FullScreen") || !_stricmp(name, "Width") || !_stricmp(name, "Height"))) {
        DWORD v = !_stricmp(name, "FullScreen") ? 0 : !_stricmp(name, "Width") ? 1280 : 720;
        if (type) *type = REG_DWORD;
        *(DWORD *)data = v; *cb = 4;
        return ERROR_SUCCESS;
    }
    return o_RQVEA(k, name, res, type, data, cb);
}

void test_init(void)
{
    iat_hook(GetModuleHandleA(0), "d3d9.dll", "Direct3DCreate9", h_Direct3DCreate9, (void **)&o_Direct3DCreate9);
    iat_hook(GetModuleHandleA(0), "advapi32.dll", "RegQueryValueExA", h_RQVEA, (void **)&o_RQVEA);
    { char p[MAX_PATH]; sprintf(p, "%snointro", g_dir); g_nointro = GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }
    probe_init();
    HMODULE exe = GetModuleHandleA(0);
    char cap[MAX_PATH];
    sprintf(g_title, "TWJP-TEST %lu", GetCurrentProcessId());
    sprintf(cap, "%scapture", g_dir); CreateDirectoryA(g_dir, 0); CreateDirectoryA(cap, 0);
    iat_hook(exe, "user32.dll", "CreateWindowExW", h_CWEW, (void **)&o_CWEW);
    iat_hook(exe, "user32.dll", "CreateWindowExA", h_CWEA, (void **)&o_CWEA);
    iat_hook(exe, "user32.dll", "SetWindowTextA", h_SWTA, (void **)&o_SWTA);
    { HMODULE px = GetModuleHandleA("PhysXLoader.dll"); if (px) iat_hook(px, "kernel32.dll", "LoadLibraryA", h_LLA, (void **)&o_LLA); glog("PhysXLoader %p", px); }
    iat_hook(exe, "advapi32.dll", "RegOpenKeyExA", h_ROKA, (void **)&o_ROKA);
    iat_hook(exe, "user32.dll", "SetForegroundWindow", h_SetForegroundWindow, 0);
    iat_hook(exe, "user32.dll", "GetForegroundWindow", h_GetForegroundWindow, 0);
    iat_hook(exe, "user32.dll", "GetActiveWindow", h_GetActiveWindow, 0);
    iat_hook(exe, "user32.dll", "ClipCursor", h_ClipCursor, 0);
    iat_hook(exe, "user32.dll", "SetCursorPos", h_SetCursorPos, 0);
    iat_hook(exe, "user32.dll", "SetWindowPos", h_SWP, (void **)&o_SWP);
    iat_hook(exe, "user32.dll", "ShowWindow", h_SW, (void **)&o_SW);
    InitializeCriticalSection(&g_qcs);
    iat_hook(exe, "dinput8.dll", "DirectInput8Create", h_DI8C, (void **)&o_DI8C);
    iat_hook(exe, "user32.dll", "GetCursorPos", h_GetCursorPos, 0);
    iat_hook(exe, "user32.dll", "GetAsyncKeyState", h_GetAsyncKeyState, 0);
    iat_hook(exe, "user32.dll", "GetKeyboardState", h_GetKeyboardState, 0);
    iat_hook(exe, "kernel32.dll", "CreateFileA", h_CFA, (void **)&o_CFA);
    CreateThread(0, 0, cmd_thread, 0, 0, 0);
}
#endif
