/* 訳文ファイルの差し込み
 *  ゲームは起動時にゲームフォルダの中を全部たどり、見つけたファイルを .wd アーカイブより優先して読む。
 *  そこで、ゲームフォルダには何も置かずに、
 *   1) TwoWorlds2_JP\text.tsv（UTF-8、利用者が直せる）から .lan（UTF-16 の文字列表）と本の .txt を
 *      TwoWorlds2_JP\cache\ に作り、
 *   2) フォルダをたどる FindFirstFileA / FindNextFileA で、ゲームフォルダ直下に Language・Quests が
 *      あるように見せ、その中身は cache から返し、
 *   3) CreateFileA / GetFileAttributesA で、ゲームフォルダの同じ相対パスを cache のファイルに向ける。
 *  訳の .lan は LanguageID を JAP にしているので、ゲームは日本語版の設定（Interface\JAP\FontsConfig.txt、
 *  和文フォント Fonts\main_J.dat、改行の方式）を使う。DLL を消せば元の英語に戻る。
 *
 *  text.tsv の形: id \t 訳（\n \t \\ はエスケープ）。# で始まる行と空行は読み飛ばす。
 *    id は .lan のキー（ファイルごとに違う英文なら "GAME_DATA1.lan#キー"）か、本の 1 行 "BOOK:<本の名前>:<行番号>"。
 *    元の .lan と本はゲームの WDFILES\*.wd から読み、訳のあるところだけ替える（訳のない行は英語のまま）。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "twjp.h"

static char g_cache[MAX_PATH];   /* ...\TwoWorlds2_JP\cache\ */
static int g_gamelen;

/* ---- cache を作る ---- */
long zinflate(const uint8_t *in, size_t inlen, uint8_t *out, size_t outlen);

static void mkdirs(const char *path)
{
    char p[MAX_PATH]; char *s;
    strcpy(p, path);
    for (s = p + 3; *s; s++) if (*s == '\\') { *s = 0; CreateDirectoryA(p, 0); *s = '\\'; }
}

typedef struct { uint8_t *b; int n, cap; } Buf;
static void bput(Buf *b, const void *p, int n)
{
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 4096; b->b = (uint8_t *)realloc(b->b, b->cap); }
    memcpy(b->b + b->n, p, n); b->n += n;
}
static void bput32(Buf *b, uint32_t v) { bput(b, &v, 4); }

static void write_file(const char *rel, const void *p, int n)
{
    char path[MAX_PATH]; FILE *f;
    sprintf(path, "%s%s", g_cache, rel);
    mkdirs(path);
    f = fopen(path, "wb");
    if (f) { fwrite(p, 1, n, f); fclose(f); }
}

/* -- 訳の表（id → UTF-16） -- */
typedef struct Tr { struct Tr *next; uint32_t h; char *k; WCHAR *v; int vl, used; } Tr;
static Tr *g_tr[1 << 16];
static int g_ntr;
static uint32_t hs(const char *s) { uint32_t h = 2166136261u; for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; } return h; }
static Tr *tr_get(const char *k)
{
    uint32_t h = hs(k); Tr *e;
    for (e = g_tr[h & 0xffff]; e; e = e->next) if (e->h == h && !strcmp(e->k, k)) return e;
    return 0;
}

/* UTF-8（エスケープつき）→ UTF-16、文字数を返す */
static int to_w(const char *s, WCHAR **out)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, 0, 0);
    WCHAR *w = (WCHAR *)malloc(n * 2 + 2), *d, *p;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    for (p = d = w; *p; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            *d++ = *p == 'n' ? '\n' : *p == 'r' ? '\r' : *p == 't' ? '\t' : *p;
        } else *d++ = *p;
    }
    *d = 0;
    *out = w;
    return (int)(d - w);
}

static int load_tsv(const char *path)
{
    int n; uint8_t *b = read_all(path, &n); char *p, *e;
    if (!b) return 0;
    p = (char *)b;
    if (n >= 3 && (uint8_t)p[0] == 0xef) p += 3;
    for (; *p; p = e) {
        char *line = p, *tab; Tr *t;
        e = strchr(p, '\n'); if (e) *e++ = 0; else e = p + strlen(p);
        { size_t L = strlen(line); if (L && line[L - 1] == '\r') line[L - 1] = 0; }
        if (line[0] == '#' || !line[0]) continue;
        tab = strchr(line, '\t'); if (!tab) continue;
        *tab++ = 0;
        t = (Tr *)calloc(1, sizeof *t);
        t->k = _strdup(line); t->h = hs(line); t->vl = to_w(tab, &t->v);
        t->next = g_tr[t->h & 0xffff]; g_tr[t->h & 0xffff] = t;
        g_ntr++;
    }
    free(b);
    return 1;
}

/* -- .wd アーカイブ: "WD" 01 03, +0x2c 目録の大きさ, +0x30 zlib(目録)
      目録: u32 個数, { u8 名前長, 名前, u8 種類, u64 位置, u32 圧縮後, u32 元, u32 予備 } -- */
#define MAXE 512
typedef struct { char name[128]; char wd[MAX_PATH]; uint64_t off; uint32_t csz, usz; } Ent;
static Ent g_ent[MAXE];
static int g_nent;
static uint64_t g_wdsig;

static int wanted(const char *n)
{
    size_t L = strlen(n);
    if (L < 5) return 0;
    if (!_strnicmp(n, "Language\\", 9) && !_stricmp(n + L - 4, ".lan")) return 1;
    if (!_strnicmp(n, "Quests\\", 7) && (!_stricmp(n + L - 4, ".lan") || !_stricmp(n + L - 4, ".txt"))) return 1;
    return 0;
}

static void scan_wd(const char *path)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    uint8_t h[0x30], *cd, *d; DWORD got; uint32_t dsz, cnt, i; long dl; uint8_t *p, *end;
    if (f == INVALID_HANDLE_VALUE) return;
    if (!ReadFile(f, h, 0x30, &got, 0) || got != 0x30 || h[0] != 'W' || h[1] != 'D') { CloseHandle(f); return; }
    dsz = *(uint32_t *)(h + 0x2c);
    cd = (uint8_t *)malloc(dsz);
    ReadFile(f, cd, dsz, &got, 0);
    CloseHandle(f);
    d = (uint8_t *)malloc(4 << 20);
    dl = zinflate(cd, got, d, 4 << 20);
    free(cd);
    if (dl < 4) { free(d); glog("wd %s: dir inflate failed", path); return; }
    cnt = *(uint32_t *)d; p = d + 4; end = d + dl;
    for (i = 0; i < cnt && p < end; i++) {
        int nl = *p++; char name[256]; Ent *e = 0; int k;
        memcpy(name, p, nl); name[nl] = 0; p += nl;
        p++;   /* 種類 */
        if (wanted(name) && nl < 128) {
            for (k = 0; k < g_nent; k++) if (!_stricmp(g_ent[k].name, name)) { e = &g_ent[k]; break; }   /* 後のアーカイブが勝つ */
            if (!e && g_nent < MAXE) e = &g_ent[g_nent++];
            if (e) {
                strcpy(e->name, name); strcpy(e->wd, path);
                e->off = *(uint64_t *)p; e->csz = *(uint32_t *)(p + 8); e->usz = *(uint32_t *)(p + 12);
            }
        }
        p += 20;
    }
    free(d);
}

static uint8_t *read_ent(const Ent *e)
{
    HANDLE f = CreateFileA(e->wd, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    uint8_t *c, *u; DWORD got; LARGE_INTEGER o;
    if (f == INVALID_HANDLE_VALUE) return 0;
    o.QuadPart = (LONGLONG)e->off;
    SetFilePointerEx(f, o, 0, FILE_BEGIN);
    c = (uint8_t *)malloc(e->csz + 4);
    ReadFile(f, c, e->csz, &got, 0);
    CloseHandle(f);
    if (e->csz == e->usz) return c;
    u = (uint8_t *)malloc(e->usz + 4);
    if (zinflate(c, got, u, e->usz) != (long)e->usz) { free(c); free(u); return 0; }
    free(c);
    return u;
}

/* .lan: "LAN\0" u32 版 u32 個数 { u32 キー長, キー, u32 文字数, UTF-16 } … 末尾 */
static int g_files, g_repl;
static void build_lan(const Ent *e)
{
    uint8_t *d = read_ent(e), *p, *end; uint32_t cnt, i; Buf o = { 0 }; const char *base;
    if (!d || memcmp(d, "LAN\0", 4)) { free(d); glog("lan %s unreadable", e->name); return; }
    base = strrchr(e->name, '\\'); base = base ? base + 1 : e->name;
    cnt = *(uint32_t *)(d + 8); p = d + 12; end = d + e->usz;
    bput(&o, d, 12);
    for (i = 0; i < cnt && p + 8 <= end; i++) {
        uint32_t kl = *(uint32_t *)p, wl; char key[512], fk[640]; Tr *t;
        const uint8_t *kp = p + 4, *wp;
        wl = *(uint32_t *)(p + 4 + kl); wp = p + 8 + kl;
        p = (uint8_t *)wp + wl * 2;
        if (kl >= sizeof key) { bput(&o, kp - 4, 8 + kl + wl * 2); continue; }
        memcpy(key, kp, kl); key[kl] = 0;
        sprintf(fk, "%s#%s", base, key);
        bput32(&o, kl); bput(&o, kp, kl);
        if (!strcmp(key, "LanguageID")) { bput32(&o, 3); bput(&o, L"JAP", 6); continue; }
        t = tr_get(fk); if (!t) t = tr_get(key);
        if (!t) { char ak[680]; sprintf(ak, "ADD:%s", fk); t = tr_get(ak); if (t) t->used = 1; }
        if (t) { bput32(&o, t->vl); bput(&o, t->v, t->vl * 2); g_repl++; }
        else { bput32(&o, wl); bput(&o, wp, wl * 2); }
    }
    /* ゲームの .lan に無いキー（exe が参照するのに英語版にも無いもの）を ADD:<ファイル名>#<キー> で足す */
    { char pre[200]; int j, L, added = 0; Tr *t;
      sprintf(pre, "ADD:%s#", base); L = (int)strlen(pre);
      for (j = 0; j < (1 << 16); j++) for (t = g_tr[j]; t; t = t->next)
          if (!t->used && !_strnicmp(t->k, pre, L)) {
              uint32_t kl = (uint32_t)strlen(t->k + L);
              bput32(&o, kl); bput(&o, t->k + L, kl); bput32(&o, t->vl); bput(&o, t->v, t->vl * 2);
              t->used = 1; added++; g_repl++;
          }
      if (added) *(uint32_t *)(o.b + 8) = cnt + added;
    }
    if (p < end) bput(&o, p, (int)(end - p));   /* 末尾 */
    write_file(e->name, o.b, o.n); g_files++;
    free(o.b); free(d);
}

/* 本（UTF-16 か 1 バイト文字の .txt）: 行ごとに BOOK:<名前>:<行番号> の訳で置き換え、UTF-16 で書く */
static void build_book(const Ent *e)
{
    uint8_t *d; WCHAR *w, *s, *nl; int wl, line = 0, any = 0; Buf o = { 0 }; char name[128], *dot; const char *base;
    base = strrchr(e->name, '\\'); base = base ? base + 1 : e->name;
    strcpy(name, base); dot = strrchr(name, '.'); if (dot) *dot = 0;
    { char k[200]; sprintf(k, "BOOK:%s:", name); if (!g_ntr) return;
      /* 訳が 1 行もない本は作らない */
      { int i; for (i = 0; i < 4000 && !any; i++) { char kk[220]; sprintf(kk, "%s%d", k, i); if (tr_get(kk)) any = 1; } } }
    if (!any) return;
    d = read_ent(e);
    if (!d) return;
    if (e->usz >= 2 && d[0] == 0xff && d[1] == 0xfe) {
        wl = (e->usz - 2) / 2; w = (WCHAR *)malloc((wl + 1) * 2); memcpy(w, d + 2, wl * 2);
    } else {
        wl = MultiByteToWideChar(1252, 0, (char *)d, e->usz, 0, 0); w = (WCHAR *)malloc((wl + 1) * 2);
        MultiByteToWideChar(1252, 0, (char *)d, e->usz, w, wl);
    }
    w[wl] = 0;
    bput(&o, "\xff\xfe", 2);
    for (s = w; ; s = nl + 1) {
        char kk[220]; Tr *t; int L, crlf = 0;
        nl = wcschr(s, '\n');
        L = nl ? (int)(nl - s) : (int)wcslen(s);
        if (L && s[L - 1] == '\r') { L--; crlf = 1; }
        sprintf(kk, "BOOK:%s:%d", name, line++);
        t = tr_get(kk);
        if (t) bput(&o, t->v, t->vl * 2); else bput(&o, s, L * 2);
        if (!nl) break;
        bput(&o, crlf ? L"\r\n" : L"\n", crlf ? 4 : 2);
    }
    write_file(e->name, o.b, o.n); g_files++;
    free(o.b); free(w); free(d);
}

static void build_cache(const char *tsv)
{
    int i;
    if (!load_tsv(tsv)) { glog("text.tsv not found"); return; }
    for (i = 0; i < g_nent; i++) {
        size_t L = strlen(g_ent[i].name);
        if (!_stricmp(g_ent[i].name + L - 4, ".lan")) build_lan(&g_ent[i]);
        else build_book(&g_ent[i]);
    }
    glog("cache built: %d files, %d of %d entries replaced", g_files, g_repl, g_ntr);
}

/* text.tsv とアーカイブが前回と同じなら作り直さない */
static void ensure_cache(void)
{
    char tsv[MAX_PATH], stamp[MAX_PATH], q[MAX_PATH], want[160], have[160] = "";
    WIN32_FILE_ATTRIBUTE_DATA a; WIN32_FIND_DATAA fd; HANDLE h; FILE *f;
    char names[32][MAX_PATH]; int nn = 0, i, j;
    sprintf(tsv, "%stext.tsv", g_dir);
    sprintf(stamp, "%sstamp.txt", g_cache);
    if (!GetFileAttributesExA(tsv, GetFileExInfoStandard, &a)) { glog("no text.tsv"); return; }
    /* WDFILES\*.wd を名前順に（後のものが同じパスを上書きする） */
    sprintf(q, "%sWDFILES\\*.wd", g_gamedir);
    h = FindFirstFileA(q, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do { if (nn < 32) { sprintf(names[nn++], "%sWDFILES\\%s", g_gamedir, fd.cFileName); g_wdsig = g_wdsig * 31 + fd.nFileSizeLow; } } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    for (i = 0; i < nn; i++) for (j = i + 1; j < nn; j++) if (_stricmp(names[i], names[j]) > 0) { char t[MAX_PATH]; strcpy(t, names[i]); strcpy(names[i], names[j]); strcpy(names[j], t); }
    sprintf(want, "%lu %lu %lu %llu %d", a.nFileSizeLow, a.ftLastWriteTime.dwLowDateTime, a.ftLastWriteTime.dwHighDateTime, (unsigned long long)g_wdsig, TWJP_CACHEVER);
    if ((f = fopen(stamp, "r")) != NULL) { fgets(have, sizeof have, f); fclose(f); }
    if (!strcmp(want, have)) { glog("cache up to date"); return; }
    for (i = 0; i < nn; i++) {
        /* 本体の .wd だけで十分（グラフィックなどの巨大な .wd も目録だけ読む） */
        scan_wd(names[i]);
    }
    glog("wd: %d archives, %d text entries", nn, g_nent);
    build_cache(tsv);
    mkdirs(stamp);
    if ((f = fopen(stamp, "w")) != NULL) { fputs(want, f); fclose(f); }
}

/* ---- パスの付け替え ---- */
/* ゲームフォルダの下のパスで、cache に同じ相対パスがあれば cache 側を out に入れて 1 */
static int map_path(const char *n, char *out)
{
    const char *rel;
    if (!n || !g_cache[0] || _strnicmp(n, g_gamedir, g_gamelen)) return 0;
    rel = n + g_gamelen;
    if (!_strnicmp(rel, "TwoWorlds2_JP\\", 14)) return 0;
    if (strlen(g_cache) + strlen(rel) >= MAX_PATH) return 0;
    sprintf(out, "%s%s", g_cache, rel);
    return 1;
}
static int exists(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }

typedef HANDLE(WINAPI *CFA_t)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static CFA_t o_CFA;
static HANDLE WINAPI h_CFA(LPCSTR n, DWORD a, DWORD sh, LPSECURITY_ATTRIBUTES sa, DWORD cd, DWORD fl, HANDLE t)
{
    char m[MAX_PATH];
    if (!(a & GENERIC_WRITE) && map_path(n, m) && exists(m)) {
        glog("redirect %s", m + strlen(g_cache));
        return o_CFA(m, a, sh, sa, cd, fl, t);
    }
    return o_CFA(n, a, sh, sa, cd, fl, t);
}

typedef DWORD(WINAPI *GFAA_t)(LPCSTR);
static GFAA_t o_GFAA;
static DWORD WINAPI h_GFAA(LPCSTR n)
{
    char m[MAX_PATH];
    DWORD r = o_GFAA(n);
    if (r == INVALID_FILE_ATTRIBUTES && map_path(n, m)) { DWORD r2 = o_GFAA(m); if (r2 != INVALID_FILE_ATTRIBUTES) return r2; }
    return r;
}

/* フォルダをたどる処理: ゲームフォルダ直下を読み終えたら、cache 直下にあってゲームフォルダに無いフォルダを足す */
#define MAXF 16
typedef struct { HANDLE h; int root, idx; WIN32_FIND_DATAA extra[8]; int nextra; } Fstate;
static Fstate g_fs[MAXF];
static CRITICAL_SECTION g_fcs;

typedef HANDLE(WINAPI *FFFA_t)(LPCSTR, LPWIN32_FIND_DATAA);
typedef BOOL(WINAPI *FNFA_t)(HANDLE, LPWIN32_FIND_DATAA);
typedef BOOL(WINAPI *FC_t)(HANDLE);
static FFFA_t o_FFFA; static FNFA_t o_FNFA; static FC_t o_FC;

static int is_root_query(const char *n)
{
    return n && (int)strlen(n) == g_gamelen + 3 && !_strnicmp(n, g_gamedir, g_gamelen) && !strcmp(n + g_gamelen, "*.*");
}

static HANDLE WINAPI h_FFFA(LPCSTR n, LPWIN32_FIND_DATAA fd)
{
    char m[MAX_PATH];
    HANDLE h = o_FFFA(n, fd);
    if (h == INVALID_HANDLE_VALUE && map_path(n, m)) {
        /* ゲームフォルダに無いフォルダの中身は cache から */
        HANDLE h2 = o_FFFA(m, fd);
        if (h2 != INVALID_HANDLE_VALUE) { glog("find redirect %s", m + strlen(g_cache)); return h2; }
        return h;
    }
    if (h != INVALID_HANDLE_VALUE && is_root_query(n)) {
        /* 足すフォルダを集める */
        char q[MAX_PATH]; WIN32_FIND_DATAA d; HANDLE c; int i;
        EnterCriticalSection(&g_fcs);
        for (i = 0; i < MAXF && g_fs[i].h; i++);
        if (i < MAXF) {
            Fstate *s = &g_fs[i];
            memset(s, 0, sizeof *s);
            s->h = h; s->root = 1;
            sprintf(q, "%s*.*", g_cache);
            c = o_FFFA(q, &d);
            if (c != INVALID_HANDLE_VALUE) {
                do {
                    char real[MAX_PATH];
                    if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || d.cFileName[0] == '.') continue;
                    sprintf(real, "%s%s", g_gamedir, d.cFileName);
                    if (exists(real)) continue;
                    if (s->nextra < 8) s->extra[s->nextra++] = d;
                } while (o_FNFA(c, &d));
                o_FC(c);
            }
        }
        LeaveCriticalSection(&g_fcs);
    }
    return h;
}

static BOOL WINAPI h_FNFA(HANDLE h, LPWIN32_FIND_DATAA fd)
{
    BOOL r = o_FNFA(h, fd);
    if (!r) {
        int i; BOOL got = FALSE;
        EnterCriticalSection(&g_fcs);
        for (i = 0; i < MAXF; i++) {
            Fstate *s = &g_fs[i];
            if (s->h != h) continue;
            if (s->idx < s->nextra) { *fd = s->extra[s->idx++]; got = TRUE; glog("find inject %s", fd->cFileName); }
            break;
        }
        LeaveCriticalSection(&g_fcs);
        if (got) { SetLastError(0); return TRUE; }
        SetLastError(ERROR_NO_MORE_FILES);
    }
    return r;
}

static BOOL WINAPI h_FC(HANDLE h)
{
    int i;
    EnterCriticalSection(&g_fcs);
    for (i = 0; i < MAXF; i++) if (g_fs[i].h == h) { g_fs[i].h = 0; break; }
    LeaveCriticalSection(&g_fcs);
    return o_FC(h);
}

void fsredir_init(void)
{
    HMODULE exe = GetModuleHandleA(0);
    InitializeCriticalSection(&g_fcs);
    g_gamelen = (int)strlen(g_gamedir);
    sprintf(g_cache, "%scache\\", g_dir);
    ensure_cache();
    o_FNFA = FindNextFileA; o_FC = FindClose;
    iat_hook(exe, "kernel32.dll", "CreateFileA", h_CFA, (void **)&o_CFA);
    iat_hook(exe, "kernel32.dll", "GetFileAttributesA", h_GFAA, (void **)&o_GFAA);
    iat_hook(exe, "kernel32.dll", "FindFirstFileA", h_FFFA, (void **)&o_FFFA);
    iat_hook(exe, "kernel32.dll", "FindNextFileA", h_FNFA, (void **)&o_FNFA);
    iat_hook(exe, "kernel32.dll", "FindClose", h_FC, (void **)&o_FC);
}
