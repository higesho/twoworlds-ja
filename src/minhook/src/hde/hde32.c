#include <string.h>
#include "hde32.h"

/* hde64.c は x64 のときだけ中身がある。ここで x64 のふりをして取り込む（解読の表だけで、機械の違いには関わらない） */
#if !defined(_M_X64) && !defined(__x86_64__)
#define __x86_64__ 1
#include "hde64.c"
#undef __x86_64__
#endif

unsigned int hde32_disasm(const void *code, hde32s *hs)
{
    const unsigned char *p = (const unsigned char *)code;
    unsigned int pre = 0, a67 = 0;
    while (pre < 4) {
        unsigned char c = p[pre];
        if (c == 0x67) a67 = 1;
        if (c == 0x66 || c == 0x67 || c == 0xF0 || c == 0xF2 || c == 0xF3 ||
            c == 0x26 || c == 0x2E || c == 0x36 || c == 0x3E || c == 0x64 || c == 0x65) pre++;
        else break;
    }
    if ((p[pre] & 0xF0) == 0x40) {               /* inc/dec r32（x64 では REX） */
        memset(hs, 0, sizeof *hs);
        hs->opcode = p[pre];
        hs->len = (uint8_t)(pre + 1);
        return hs->len;
    }
    if (p[pre] >= 0xA0 && p[pre] <= 0xA3) {      /* mov al/eax <-> [moffs32]（x64 では 8 バイト） */
        memset(hs, 0, sizeof *hs);
        hs->opcode = p[pre];
        hs->len = (uint8_t)(pre + 1 + (a67 ? 2 : 4));
        return hs->len;
    }
    return hde64_disasm(code, hs);
}
