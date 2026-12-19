/* 起動時のオープニング（Video\Intro*.wmv）の日本語字幕
 *  ゲームは新しいゲーム開始時のカットシーン（Cut*.abc）には自前で字幕を出すが、
 *  起動時に流れる Intro5 では .abc を読むだけで字幕を描かない（英語版は焼き込みの英文のみ）。
 *  そこで Intro*.abc が開かれた時刻を起点に、.abc の時刻表どおり訳を Present の直前に描く。
 *  文字は d3dx9_31.dll（ゲームが使うもの）の ID3DXFont で、同梱フォントを GDI に私的登録して使う。
 *  Esc・Space・Enter・クリックで動画を飛ばしたら消す。
 */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "twjp.h"
#include "minhook/include/MinHook.h"

/* ---- ID3DXFont の最小定義（d3dx9.h を使わない） ---- */
typedef struct XFont XFont;
typedef struct {
    HRESULT(WINAPI *QueryInterface)(XFont *, REFIID, void **);
    ULONG(WINAPI *AddRef)(XFont *);
    ULONG(WINAPI *Release)(XFont *);
    void *GetDevice, *GetDescA, *GetDescW, *GetTextMetricsA, *GetTextMetricsW, *GetDC, *GetGlyphData,
         *PreloadCharacters, *PreloadGlyphs, *PreloadTextA, *PreloadTextW, *DrawTextA;
    INT(WINAPI *DrawTextW)(XFont *, void *sprite, LPCWSTR s, INT n, RECT *r, DWORD fmt, DWORD color);
    HRESULT(WINAPI *OnLostDevice)(XFont *);
    HRESULT(WINAPI *OnResetDevice)(XFont *);
} XFontVtbl;
struct XFont { const XFontVtbl *v; };
typedef HRESULT(WINAPI *CreateFontW_t)(IDirect3DDevice9 *, INT, UINT, UINT, UINT, BOOL, DWORD, DWORD, DWORD, DWORD, LPCWSTR, XFont **);

#define MAXCUE 64
typedef struct { DWORD st, en; char key[64]; } Cue;
static Cue g_cue[MAXCUE];
static int g_ncue;
static volatile int g_on;
static volatile LONG g_skip;
static DWORD g_t0, g_end;
static HWND g_hwnd_ms;
static XFont *g_xf;
static int g_xf_h;
static int g_fontreg;

/* "00:00:05:99" → ミリ秒 */
static DWORD abc_time(const char *s)
{
    int h, m, sec, cs;
    if (sscanf(s, "%d:%d:%d:%d", &h, &m, &sec, &cs) != 4) return 0;
    return (DWORD)(((h * 60 + m) * 60 + sec) * 1000 + cs * 10);
}

static void load_abc(const char *path)
{
    int n; char *b = (char *)read_all(path, &n), *p, *e;
    g_ncue = 0; g_end = 0;
    if (!b) return;
    for (p = b; *p && g_ncue < MAXCUE; p = e) {
        char a[32], z[32], k[64];
        e = strchr(p, '\n'); if (!e) e = p + strlen(p); else e++;
        if (sscanf(p, "%31s %31s %63s", a, z, k) == 3) {
            Cue *c = &g_cue[g_ncue];
            c->st = abc_time(a); c->en = abc_time(z);
            strcpy(c->key, k);
            if (c->en > c->st && text_get(k)) { if (c->en > g_end) g_end = c->en; g_ncue++; }
        }
    }
    free(b);
}

/* ---- CreateFileA: Video\Intro*.abc を見張る ---- */
typedef HANDLE(WINAPI *CFA_t)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static CFA_t o_CFA;
static HANDLE WINAPI h_CFA(LPCSTR n, DWORD a, DWORD sh, LPSECURITY_ATTRIBUTES sa, DWORD cd, DWORD fl, HANDLE t)
{
    HANDLE h = o_CFA(n, a, sh, sa, cd, fl, t);
    DWORD err = GetLastError();
    if (n && h != INVALID_HANDLE_VALUE) {
        const char *b = strrchr(n, '\\'); size_t L;
        b = b ? b + 1 : n; L = strlen(b);
        if (!_strnicmp(b, "Intro", 5) && L > 4 && !_stricmp(b + L - 4, ".abc")) {
            load_abc(n);
            g_t0 = GetTickCount(); g_skip = 0;
            g_on = g_ncue > 0;
            glog("movsub %s: %d cues, end %u", b, g_ncue, g_end);
        }
    }
    SetLastError(err);
    return h;
}

void movsub_skip(void) { g_skip = 1; }

/* 動画はどのキーでも飛ばせるので、前面のときにキーかマウスのボタンが押されたら消す */
static int skip_pressed(void)
{
    int vk;
    if (g_skip) return 1;
    if (!g_hwnd_ms || GetForegroundWindow() != g_hwnd_ms) return 0;
    for (vk = 1; vk < 0xff; vk++) {
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || (vk >= VK_LSHIFT && vk <= VK_RMENU)) continue;
        if (GetAsyncKeyState(vk) & 0x8000) return 1;
    }
    return 0;
}

static void draw(IDirect3DDevice9 *d)
{
    DWORD t = GetTickCount() - g_t0;
    IDirect3DSurface9 *bb = 0; D3DSURFACE_DESC desc;
    const WCHAR *s = 0; int i, W, H;
    if (t > g_end + 500 || (t > 300 && skip_pressed())) { g_on = 0; g_skip = 0; return; }
    for (i = 0; i < g_ncue; i++) if (t >= g_cue[i].st && t < g_cue[i].en) { s = text_get(g_cue[i].key); break; }
    if (!s) return;
    if (FAILED(IDirect3DDevice9_GetBackBuffer(d, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    IDirect3DSurface9_GetDesc(bb, &desc);
    IDirect3DSurface9_Release(bb);
    W = desc.Width; H = desc.Height;
    if (!g_fontreg) {
        int n; uint8_t *f = text_font(&n); DWORD cnt = 0;
        g_fontreg = 1;
        if (f) AddFontMemResourceEx(f, n, 0, &cnt);
    }
    {
        int fh = H / 22;
        if (fh < 14) fh = 14;
        if (g_xf && g_xf_h != fh) { g_xf->v->Release(g_xf); g_xf = 0; }
        if (!g_xf) {
            HMODULE m = GetModuleHandleA("d3dx9_31.dll");
            CreateFontW_t cf = m ? (CreateFontW_t)GetProcAddress(m, "D3DXCreateFontW") : 0;
            if (!cf || FAILED(cf(d, fh, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH, L"BIZ UDMincho", &g_xf))) { g_xf = 0; g_on = 0; return; }
            g_xf_h = fh;
        }
    }
    if (SUCCEEDED(IDirect3DDevice9_BeginScene(d))) {
        static const int off[8][2] = { {-2,0},{2,0},{0,-2},{0,2},{-2,-2},{2,-2},{-2,2},{2,2} };
        RECT r0 = { W / 10, H * 80 / 100, W - W / 10, H - H / 40 }, r;
        DWORD fmt = DT_CENTER | DT_WORDBREAK | DT_NOCLIP;
        for (i = 0; i < 8; i++) {
            r = r0; OffsetRect(&r, off[i][0], off[i][1]);
            g_xf->v->DrawTextW(g_xf, 0, s, -1, &r, fmt, 0xff000000);
        }
        r = r0;
        g_xf->v->DrawTextW(g_xf, 0, s, -1, &r, fmt, 0xfff0f0f0);
        IDirect3DDevice9_EndScene(d);
    }
}

/* ---- D3D9 ---- */
typedef HRESULT(WINAPI *Present_t)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);
typedef HRESULT(WINAPI *Reset_t)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);
static Present_t o_Present;
static Reset_t o_Reset;

static HRESULT WINAPI h_Present(IDirect3DDevice9 *d, const RECT *a, const RECT *b, HWND w, const RGNDATA *r)
{
    if (g_on) draw(d);
#ifdef TWJP_TEST
    test_present(d);
#endif
    return o_Present(d, a, b, w, r);
}

static HRESULT WINAPI h_Reset(IDirect3DDevice9 *d, D3DPRESENT_PARAMETERS *pp)
{
    HRESULT r;
    if (g_xf) g_xf->v->OnLostDevice(g_xf);
    r = o_Reset(d, pp);
    if (g_xf && SUCCEEDED(r)) g_xf->v->OnResetDevice(g_xf);
    return r;
}

void movsub_on_device(void *dev, HWND w)
{
    void **vt = *(void ***)dev;
    static int done;
    g_hwnd_ms = w;
    if (done) return;
    done = 1;
    if (MH_CreateHook(vt[17], h_Present, (void **)&o_Present) == MH_OK) MH_EnableHook(vt[17]);
    if (MH_CreateHook(vt[16], h_Reset, (void **)&o_Reset) == MH_OK) MH_EnableHook(vt[16]);
}

void movsub_init(void)
{
    iat_hook(GetModuleHandleA(0), "kernel32.dll", "CreateFileA", h_CFA, (void **)&o_CFA);
}
