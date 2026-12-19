/* 訳文の差し込みとフォントの差し替え
 *  - 言語表（.lan）を読み終えるたびに、ゲームの翻訳ハッシュ表を走査し、
 *    TwoWorlds_JP\text.tsv にあるキーの値を日本語の文字列オブジェクトに差し替える
 *  - UI フォント（Fonts\*.dat、XOR された TrueType）の読み込み直後に、中身を同梱の和文 TrueType に替える
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>
#include <ctype.h>
#include "twjp.h"
#include "minhook/include/MinHook.h"

/* ---- 訳の表 ---- */
typedef struct Ent { struct Ent *next, *all; uint32_t h; char *k; WCHAR *v; int vlen; void *obj; int seen; } Ent;
static Ent *g_tab[1 << 15];
static Ent *g_all;   /* 読んだ順の逆の全件 */
int g_ntr;

static uint32_t hashs(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
    return h;
}

static Ent *tab_get(const char *k)
{
    uint32_t h = hashs(k);
    Ent *e;
    for (e = g_tab[h & 0x7fff]; e; e = e->next) if (e->h == h && !strcmp(e->k, k)) return e;
    return 0;
}

/* TSV の 1 行: キー <TAB> 訳（\n \t \\ はエスケープ） */
static void unesc(WCHAR *s)
{
    WCHAR *d = s;
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            if (*s == 'n') *d++ = '\n';
            else if (*s == 'r') *d++ = '\r';
            else if (*s == 't') *d++ = '\t';
            else *d++ = *s;
        } else *d++ = *s;
    }
    *d = 0;
}

void text_load(void)
{
    char path[MAX_PATH]; int n; uint8_t *b; char *p, *e;
    sprintf(path, "%stext.tsv", g_dir);
    b = read_all(path, &n);
    if (!b) { glog("text.tsv not found"); return; }
    p = (char *)b;
    if (n >= 3 && (uint8_t)p[0] == 0xef) p += 3;
    for (; *p; p = e) {
        char *tab, *line = p; int wl; WCHAR *w; Ent *en; uint32_t h;
        e = strchr(p, '\n'); if (e) *e++ = 0; else e = p + strlen(p);
        if (e - line > 1 && e[-2] == '\r') e[-2] = 0;
        if (line[0] == '#' || !line[0]) continue;
        tab = strchr(line, '\t'); if (!tab) continue;
        *tab++ = 0;
        wl = MultiByteToWideChar(CP_UTF8, 0, tab, -1, 0, 0);
        w = (WCHAR *)malloc(wl * 2);
        MultiByteToWideChar(CP_UTF8, 0, tab, -1, w, wl);
        unesc(w);
        h = hashs(line);
        en = (Ent *)calloc(1, sizeof(Ent));
        en->h = h; en->k = _strdup(line); en->v = w; en->vlen = (int)wcslen(w);
        en->next = g_tab[h & 0x7fff]; g_tab[h & 0x7fff] = en;
        en->all = g_all; g_all = en;
        g_ntr++;
    }
    free(b);
    glog("text.tsv: %d entries", g_ntr);
}

/* ゲームの文字列オブジェクト: +0 種別(byte) +4 参照数 +8 容量 +0xc 長さ +0x10 文字列。
   参照数を大きくしておき、ゲームが解放しないようにする */
#define OBJ_PINNED 0x40000000
static void *make_wobj(Ent *e)
{
    uint8_t *o;
    if (e->obj) return e->obj;
    o = (uint8_t *)calloc(1, 0x10 + (e->vlen + 1) * 2 + 8);
    *(uint32_t *)(o + 4) = OBJ_PINNED;
    *(uint32_t *)(o + 8) = e->vlen;
    *(uint32_t *)(o + 0xc) = e->vlen;
    memcpy(o + 0x10, e->v, e->vlen * 2);
    e->obj = o;
    return o;
}

/* ゲームの .lan に無いキー（Intro5.abc が指す CUTSCENE_1_5..1_13 など）を表に足す。
   節点はゲームの関数で取り、キーは 8 ビットの文字列オブジェクトを自前で作る（固定して解放させない） */
static uint32_t game_hash(const char *s)
{
    uint32_t h = 0;
    for (; *s; s++) h = h * 33 + (uint32_t)tolower((uint8_t)*s);
    return h;
}

static uint32_t *new_node(void)
{
    uint32_t f = A_NEWNODE, r;
    __asm {
        call f
        mov r, eax
    }
    return (uint32_t *)r;
}

static void insert_missing(void)
{
    uint32_t **buckets = *(uint32_t ***)A_HASHBUCKETS;
    uint32_t cnt = *(uint32_t *)A_HASHCOUNT;
    Ent *e; int ins = 0;
    if (!buckets || !cnt) return;
    for (e = g_all; e; e = e->all) {
        uint32_t b, *nd; int kl; uint8_t *ko;
        if (e->seen) continue;
        b = game_hash(e->k) % cnt;
        for (nd = buckets[b]; nd; nd = (uint32_t *)nd[0])
            if (nd[2] && !_stricmp((char *)nd[2] + 0x10, e->k)) break;
        e->seen = 1;
        if (nd) continue;
        nd = new_node();
        if (!nd) return;
        kl = (int)strlen(e->k);
        ko = (uint8_t *)calloc(1, 0x10 + kl + 8);
        *(uint32_t *)(ko + 4) = OBJ_PINNED;
        *(uint32_t *)(ko + 8) = kl; *(uint32_t *)(ko + 0xc) = kl;
        memcpy(ko + 0x10, e->k, kl);
        if (nd[2]) (*(uint32_t *)(nd[2] + 4))--;   /* new_node が入れた空文字列の参照を返す */
        if (nd[3]) (*(uint32_t *)(nd[3] + 4))--;
        nd[1] = b; nd[2] = (uint32_t)ko; nd[3] = (uint32_t)make_wobj(e);
        nd[0] = (uint32_t)buckets[b]; buckets[b] = nd;
        ins++;
    }
    if (ins) glog("insert_missing: %d keys added", ins);
}

static int g_applied;
static void apply_table(void)
{
    uint32_t **buckets = *(uint32_t ***)A_HASHBUCKETS;
    uint32_t cnt = *(uint32_t *)A_HASHCOUNT, i;
    int rep = 0, total = 0;
    if (!buckets || !g_ntr) return;
    for (i = 0; i < cnt; i++) {
        uint32_t *nd;
        for (nd = buckets[i]; nd; nd = (uint32_t *)nd[0]) {
            uint8_t *kobj = (uint8_t *)nd[2], *vobj = (uint8_t *)nd[3];
            Ent *e;
            total++;
            if (!kobj) continue;
            if (vobj && *(uint32_t *)(vobj + 4) >= OBJ_PINNED) continue;
            e = tab_get((char *)(kobj + 0x10));
            if (!e) continue;
            e->seen = 1;
            nd[3] = (uint32_t)make_wobj(e);
            rep++;
        }
    }
    g_applied += rep;
    glog("apply_table: %d nodes, %d replaced (total %d)", total, rep, g_applied);
    insert_missing();
}

typedef int(__cdecl *LanParse_t)(void *stream);
static LanParse_t o_LanParse;
static int __cdecl h_LanParse(void *stream)
{
    int r = o_LanParse(stream);
    apply_table();
    return r;
}

/* ---- フォント ---- */
static uint8_t *g_font; static int g_fontn;
uint8_t *text_font(int *n) { if (n) *n = g_fontn; return g_font; }
const WCHAR *text_get(const char *k) { Ent *e = tab_get(k); return e ? e->v : 0; }
typedef int(__stdcall *FontLoad_t)(uint32_t *holder, const char *path);
static FontLoad_t o_FontLoad;

static const char g_allocfile[] = "twjp";
static void *game_alloc(int n)
{
    void *r; uint32_t f = A_GAMEALLOC;
    __asm {
        push edi
        mov edi, n
        push offset g_allocfile
        push 1
        call f
        add esp, 8
        pop edi
        mov r, eax
    }
    return r;
}

static int __stdcall h_FontLoad(uint32_t *holder, const char *path)
{
    int r = o_FontLoad(holder, path);
    glog("font load %s r=%d size=%d", path, r, holder ? holder[1] : -1);
#ifdef TWJP_TEST
    if (r && holder && holder[0]) {
        char p[MAX_PATH]; FILE *f;
        sprintf(p, "%sorig_font.ttf", g_dir);
        if ((f = fopen(p, "wb")) != NULL) { fwrite((void *)holder[0], 1, holder[1], f); fclose(f); }
    }
#endif
    if (r && g_font && holder) {
        void *m = game_alloc(g_fontn);
        if (m) {
            memcpy(m, g_font, g_fontn);
            holder[0] = (uint32_t)m;
            holder[1] = g_fontn;
        }
    }
    return r;
}

/* The game caches per-font glyph width tables in "Saved Games\...\FontsCache\NNNNNNNN.tmp".
   Those were built from the English font, so point the JP build at its own folder. */
static void redirect_fontcache(void)
{
    static const char *pats[] = { "FontsCache\\*.tmp", "FontsCache\\????????.tmp" };
    BYTE *base = (BYTE *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    DWORD size = nt->OptionalHeader.SizeOfImage;
    int i;
    for (i = 0; i < 2; i++) {
        int n = (int)strlen(pats[i]) + 1;
        DWORD o;
        for (o = 0x1000; o + n < size; o++) {
            if (base[o] == 'F' && base[o - 1] == 0 && memcmp(base + o, pats[i], n) == 0) {
                tw_wr((uint32_t)(base + o), "FontsCacJP", 10);
                glog("fontcache redirect %08x", (uint32_t)(base + o));
                break;
            }
        }
    }
}

/* 禁則（ぶら下げ）: 行末からはみ出す文字が句読点・閉じ括弧なら、改行せずにその行に残す。
   折り返しは「単語（空白まで）」単位で、日本語は 1 文字ずつ切られる。切れ目の判定
   cmp edx,[ecx+8] / jg 改行 / mov eax,edx の 5 バイトをこの関数への jmp に替える。
   文字は [esp+0x10]（word）。続けてぶら下げるのは 2 文字まで。 */
static uint32_t g_wrap_nb, g_wrap_br;
static int g_hang;
static int __cdecl wrap_hang(unsigned c)
{
    static const WCHAR set[] = L"、。，．！？」』）】〕〉》］｝・：；…‥ー～ぁぃぅぇぉっゃゅょァィゥェォッャュョ,.!?)]:;";
    if (c && wcschr(set, (WCHAR)c) && g_hang < 2) { g_hang++; return 1; }
    g_hang = 0;
    return 0;
}
__declspec(naked) static void wrap_cave(void)
{
    __asm {
        cmp edx, dword ptr [ecx + 8]
        jle nobreak
        push eax
        push ecx
        push edx
        movzx eax, word ptr [esp + 0x1c]
        push eax
        call wrap_hang
        add esp, 4
        test eax, eax
        pop edx
        pop ecx
        pop eax
        jnz nobreak
        jmp dword ptr [g_wrap_br]
    nobreak:
        jmp dword ptr [g_wrap_nb]
    }
}
static void hook_wrap(void)
{
    BYTE j[5]; const BYTE want[5] = { 0x3b, 0x51, 0x08, 0x7f, 0x04 };
    uint32_t a = A_WRAPCHK;
    if (!a || memcmp((void *)a, want, 5)) { glog("wrap hook: site mismatch"); return; }
    g_wrap_nb = a + 5; g_wrap_br = a + 9;
    j[0] = 0xe9; *(int32_t *)(j + 1) = (int32_t)((uint32_t)wrap_cave - (a + 5));
    tw_wr(a, j, 5);
    glog("wrap hook %08x", a);
}

void text_init(void)
{
    char path[MAX_PATH];
    redirect_fontcache();
    text_load();
    sprintf(path, "%sfont.ttf", g_dir);
    g_font = read_all(path, &g_fontn);
    glog("font.ttf %d bytes", g_font ? g_fontn : 0);
    if (A_LANPARSE && MH_CreateHook((void *)A_LANPARSE, h_LanParse, (void **)&o_LanParse) == MH_OK) MH_EnableHook((void *)A_LANPARSE);
    if (A_FONTLOAD && MH_CreateHook((void *)A_FONTLOAD, h_FontLoad, (void **)&o_FontLoad) == MH_OK) MH_EnableHook((void *)A_FONTLOAD);
    hook_wrap();
}
