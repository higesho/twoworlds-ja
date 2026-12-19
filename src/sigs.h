/* 検索式フックのパターン（tools/mksig.py が TwoWorlds.exe 1.7 の .text から作る。手で直さない）
   pat: 伏せ字付きバイト列、off: 一致位置から目的の位置までの距離
   kind 0: その位置、1: その位置の 4 バイト値（即値のアドレス）、2: その位置の call の行き先 */
#pragma once
typedef struct { const char *name, *pat; int off, kind; } Sig;
enum { S_LANPARSE, S_FONTLOAD, S_GAMEALLOC, S_HASHBUCKETS, S_HASHCOUNT, S_NEWNODE, S_WRAPCHK, S_COUNT };
#ifdef TWJP_SIGS_TABLE
static const Sig g_sigs[S_COUNT] = {
    { "LANPARSE", "6a ff 68 ?? ?? ?? ?? ?? ?? ?? 00 00 00 50 64 89 25 00 00 00 00 83 ?? ?? ?? ?? ?? ?? ?? 53 55 56 33 f6 3b c6 57 89 74 24 20 8d 4e 01", 0, 0 },   /* 1.7 007b4130 */
    { "FONTLOAD", "83 ec 20 53 8b 5c 24 28 56 b0 ?? ?? ?? ?? 88 44", 0, 0 },   /* 1.7 0073e550 */
    { "GAMEALLOC", "85 ff 7f 2c a1 ?? ?? ?? ?? 85 c0 c7 05 ?? ?? ?? ?? 47 02 00", 0, 0 },   /* 1.7 0079cb20 */
    { "HASHBUCKETS", "?? ?? ?? ?? 85 c0 8b da 74 37 8b 34 98 85 f6 74", 0, 1 },   /* 1.7 007b424c */
    { "HASHCOUNT", "e1 8b 0d ?? ?? ?? ?? 33 d2 8b c6 f7 f1 a1 ?? ?? ?? ?? 85", 3, 1 },   /* 1.7 007b4241 */
    { "NEWNODE", "a1 ?? ?? ?? ?? 85 c0 75 10 a1 ?? ?? ?? ?? 50 e8 ?? ?? ?? ?? a1 ?? ?? ?? ?? 8b 08 ba 01 00 00 00 01 15 ?? ?? ?? ?? 89 0d ?? ?? ?? ?? c7 40 08 00 00 00 00 8b 0d ?? ?? ?? ?? 85 c9 74 06 89 48 08 01 51 04 c7 40 0c 00 00 00 00 8b 0d", 0, 0 },   /* 1.7 007b6b70 */
    { "WRAPCHK", "3b 51 08 7f 04 8b c2 eb 59 8b 51 04 50 03 d0 51", 0, 0 },   /* 1.7 006d0a4f */
};
#endif
