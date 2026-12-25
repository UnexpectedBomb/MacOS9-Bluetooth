#!/usr/bin/env python3
"""test_sndpatch.py -- runs the 68K patch of src/bt_sndpatch.h in an emulator.

Needs unicorn (pip install unicorn); says so and passes over the test without it."""
import os, re, struct, sys
try:
    from unicorn import Uc, UcError, UC_ARCH_M68K, UC_MODE_BIG_ENDIAN, UC_HOOK_CODE
    from unicorn.m68k_const import *
except ImportError:
    print('test_sndpatch: SKIPPED, no unicorn'); sys.exit(0)

src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'bt_sndpatch.h')).read()
words = [int(w, 0) for w in re.findall(r'0x[0-9A-F]+|\b0\b', re.sub(r'/\*.*?\*/', '', src[src.index('kSndPatch[BT_PATCH_WORDS] = {') + 30:src.index('};\n\n#endif')], flags=re.S))]
at = {k: int(v) for k, v in re.findall(r'(kPat\w+) = (\d+)', src)}
assert len(words) == int(re.search(r'BT_PATCH_WORDS (\d+)', src).group(1)), len(words)
CODE, ORIG, DATA, STACK, BACK, ARG = 0x1000, 0x2000, 0x3000, 0x8000, 0x5000, 0x3100
ASKED, FOR, PRESENT, SPK = DATA, DATA + 4, DATA + 8, DATA + 12
for name, addr in (('kPatOrig1', ORIG), ('kPatOrig2', ORIG), ('kPatAsked', ASKED), ('kPatShownFor', FOR),
                   ('kPatPresent', PRESENT), ('kPatSpeaker', SPK)):
    assert words[at[name]] == 0 and words[at[name] + 1] == 0, name
    words[at[name]], words[at[name] + 1] = addr >> 16, addr & 0xFFFF

def run(selector, default, shown, present, speaker, err=0):
    u = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
    u.mem_map(0, 0x10000)
    u.mem_write(CODE, struct.pack('>%dH' % len(words), *words))
    # original: a0=(sp)+; a1=(sp)+; move.l #default,(a1); move.w #err,(sp); jmp (a0)
    u.mem_write(ORIG, struct.pack('>HHHIHHH', 0x205F, 0x225F, 0x22BC, default, 0x3EBC, err & 0xFFFF, 0x4ED0))
    u.mem_write(BACK, b'\x4e\x71' * 4)
    u.mem_write(DATA, struct.pack('>IIII', 7, shown, present, speaker))
    sp = STACK
    u.mem_write(sp, struct.pack('>IIHI', BACK, ARG, 0xDEAD, 0xCAFEBABE))
    u.reg_write(UC_M68K_REG_A7, sp)
    u.reg_write(UC_M68K_REG_D0, selector)
    seen = []
    u.hook_add(UC_HOOK_CODE, lambda uc, a, s, d: seen.append(uc.reg_read(UC_M68K_REG_D0)) if a == ORIG else None)
    u.emu_start(CODE, BACK, count=200)
    assert u.reg_read(UC_M68K_REG_PC) == BACK, 'returns to its caller'
    assert u.reg_read(UC_M68K_REG_A7) == sp + 8, 'pops its argument'
    assert seen == [selector], 'the original runs once, with its selector'
    res, guard = struct.unpack('>hI', u.mem_read(sp + 8, 6))
    assert guard == 0xCAFEBABE, 'the stack above is intact'
    return struct.unpack('>I', u.mem_read(ARG, 4))[0], res, struct.unpack('>I', u.mem_read(ASKED, 4))[0]

GET, SET, US, SPKR = 0x021C0018, 0x02200018, 0x20247, 0x10027
assert run(GET, US, US, 0, SPKR) == (SPKR, 0, 8), 'away: the speakers'
assert run(GET, US, US, 1, SPKR) == (US, 0, 8), 'connected: ours'
assert run(GET, SPKR, US, 0, SPKR) == (SPKR, 0, 8), 'another choice stays'
assert run(GET, 0x99, US, 0, SPKR) == (0x99, 0, 8), 'a third output stays'
assert run(GET, US, US, 0, 0) == (US, 0, 8), 'no speakers known'
assert run(GET, US, 0xFFFFFFFF, 0, SPKR) == (US, 0, 8), 'switched off'
assert run(GET, US, US, 1, SPKR, -200) == (US, -200, 8), 'errors go through'
assert run(SET, US, US, 0, SPKR) == (US, 0, 7), 'other calls pass untouched'
print('all sndpatch tests passed')
