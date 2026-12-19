# 検索式フックのパターンを TwoWorlds.exe（1.7）の .text から作り、src/sigs.h に書く
#   python tools/mksig.py [TwoWorlds.exe のパス]
# 各パターンは「伏せ字付きバイト列」「一致位置からの距離」「種類」。実行時は DLL が .text を検索して位置を得る。
#   種類 0: 一致位置+距離がその関数
#   種類 1: 一致位置+距離にある 4 バイトの値（命令の即値＝データのアドレス）
#   種類 2: 一致位置+距離にある call（e8 rel32）の行き先
#   伏せる: イメージ内を指す 4 バイト値（この exe には再配置表がないので値で判断）、call/jmp/jcc の rel32
import os, struct, sys
import pefile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
EXE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, '..', 'TwoWorlds.exe')

pe = pefile.PE(EXE)
BASE = pe.OPTIONAL_HEADER.ImageBase
IEND = BASE + pe.OPTIONAL_HEADER.SizeOfImage
for s in pe.sections:
    if s.Name.rstrip(b'\0') == b'.text':
        CVA = BASE + s.VirtualAddress
        CODE = s.get_data()[:s.Misc_VirtualSize]

MASKED = bytearray(len(CODE))
for i in range(len(CODE) - 3):
    v = struct.unpack_from('<I', CODE, i)[0]
    if BASE + 0x1000 <= v < IEND:
        for k in range(4): MASKED[i + k] = 1
for i in range(len(CODE) - 5):
    b = CODE[i]
    if b in (0xe8, 0xe9):
        t = CVA + i + 5 + struct.unpack_from('<i', CODE, i + 1)[0]
        if CVA <= t < CVA + len(CODE):
            for k in range(1, 5): MASKED[i + k] = 1
    if b == 0x0f and 0x80 <= CODE[i + 1] <= 0x8f and i + 6 <= len(CODE):
        t = CVA + i + 6 + struct.unpack_from('<i', CODE, i + 2)[0]
        if CVA <= t < CVA + len(CODE):
            for k in range(2, 6): MASKED[i + k] = 1

def hits(lo, hi, limit=2):
    pat = CODE[lo:hi]; m = [not MASKED[j] for j in range(lo, hi)]
    k = next((j for j in range(len(m) - 3) if all(m[j:j + 4])), None)
    if k is None: return None
    key = pat[k:k + 4]; out = []; i = CODE.find(key)
    while i >= 0:
        s = i - k
        if s >= 0 and s + len(pat) <= len(CODE) and all(not mm or CODE[s + j] == pat[j] for j, mm in enumerate(m)):
            out.append(s)
            if len(out) >= limit: break
        i = CODE.find(key, i + 1)
    return out

def make(va, pres=(0, 8, 16, 24, 32), minpost=16):
    t = va - CVA
    for post in range(minpost, 129, 4):
        for pre in pres:
            lo, hi = t - pre, t + post
            if lo < 0: continue
            if sum(1 for j in range(lo, hi) if not MASKED[j]) < 10: continue
            if hits(lo, hi) == [lo]:
                s = ' '.join('??' if MASKED[j] else '%02x' % CODE[j] for j in range(lo, hi))
                return s, pre
    return None

def calls_to(target):
    out = []
    for i in range(len(CODE) - 5):
        if CODE[i] == 0xe8 and CVA + i + 5 + struct.unpack_from('<i', CODE, i + 1)[0] == target: out.append(CVA + i)
    return out

def imm_refs(value):
    """value を即値／変位に持つ命令の、その 4 バイトの位置"""
    key = struct.pack('<I', value); out = []; i = CODE.find(key)
    while i >= 0:
        out.append(CVA + i); i = CODE.find(key, i + 1)
    return out

# (名前, 1.7 での位置, 種類)。種類 0 は関数の先頭で探し、見つからなければその関数を呼ぶ call の位置で探す（種類 2）
SIGS = [
    ('LANPARSE',   0x7b4130, 0),   # .lan を 1 本読む（cdecl, stream）
    ('FONTLOAD',   0x73e550, 0),   # Fonts\Index_*.dat を読んで復号（stdcall holder, path）
    ('GAMEALLOC',  0x79cb20, 0),   # 確保（edi=サイズ, push file, push line）
    ('HASHBUCKETS', 0xa7e850, 1),  # 翻訳ハッシュ表のバケツ配列
    ('HASHCOUNT',  0xa7e854, 1),   # そのバケツ数
    ('NEWNODE',    0x7b6b70, 0),
    ('WRAPCHK',    0x6d0a4f, 0),   # 折り返し: cmp edx,[ecx+8] / jg 改行 / mov eax,edx（ぶら下げ禁則の差し込み口）   # 翻訳表の節点を 1 つ取る（引数なし、eax=節点 {next, bucket, keyobj, valobj}）
]

if __name__ == '__main__':
    out = []
    for name, va, kind in SIGS:
        r = None
        if kind == 0:
            r = make(va, (0,))
            if r: s, pre = r; out.append((name, s, pre, 0, va))
            else:
                for site in calls_to(va):
                    r = make(site)
                    if r: s, pre = r; out.append((name, s, pre, 2, site)); break
        else:
            for site in imm_refs(va):
                r = make(site, (0, 1, 2, 3, 6, 8, 12, 16))
                if r: s, pre = r; out.append((name, s, pre, 1, site)); break
        if not r: raise SystemExit('not unique: %s %08x' % (name, va))
        print('%-11s kind=%d site=%08x pre=%2d len=%d' % (name, out[-1][3], out[-1][4], out[-1][2], len(out[-1][1].split())))
    lines = ['    { "%s", "%s", %d, %d },   /* 1.7 %08x */' % (n, s, pre, k, site) for n, s, pre, k, site in out]
    hdr = ('/* 検索式フックのパターン（tools/mksig.py が TwoWorlds.exe 1.7 の .text から作る。手で直さない）\n'
           '   pat: 伏せ字付きバイト列、off: 一致位置から目的の位置までの距離\n'
           '   kind 0: その位置、1: その位置の 4 バイト値（即値のアドレス）、2: その位置の call の行き先 */\n'
           '#pragma once\n'
           'typedef struct { const char *name, *pat; int off, kind; } Sig;\n'
           'enum { ' + ', '.join('S_' + e[0] for e in SIGS) + ', S_COUNT };\n'
           '#ifdef TWJP_SIGS_TABLE\n'
           'static const Sig g_sigs[S_COUNT] = {\n' + '\n'.join(lines) + '\n};\n'
           '#endif\n')
    p = os.path.join(ROOT, 'src', 'sigs.h')
    open(p, 'w', encoding='utf-8', newline='\r\n').write(hdr)
    print(p)
