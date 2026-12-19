/* IVAN 日本語化: 32 ビット版のための hde32 の代わり。
 * hde64 の解読に、x86 と x64 で長さが違う命令（inc/dec r32 = 0x40-0x4F、mov moffs = 0xA0-0xA3）だけ足す。
 * フックする関数の入り口（push ebp / mov ebp,esp / push r / sub esp,imm）はどちらでも同じ長さ。 */
#pragma once
#include "hde64.h"
typedef hde64s hde32s;
unsigned int hde32_disasm(const void *code, hde32s *hs);
