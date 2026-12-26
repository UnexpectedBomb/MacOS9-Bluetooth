#!/usr/bin/env python3
"""bin-to-c.py <in> <out.c> <name> -- a file as a C array, aligned to 16 bytes as a PEF wants."""
import sys

data = open(sys.argv[1], 'rb').read()
name = sys.argv[3]
assert data and (name != 'kSoundCode' or data[:12] == b'Joy!peffpwpc'), 'not a PowerPC PEF'
with open(sys.argv[2], 'w') as f:
    f.write('extern const unsigned char %s[];\nextern const unsigned long %sSize;\n' % (name, name))
    f.write('const unsigned long %sSize = %d;\n' % (name, len(data)))
    f.write('const unsigned char %s[] __attribute__((aligned(16))) = {\n' % name)
    for i in range(0, len(data), 16):
        f.write(','.join(str(b) for b in data[i:i + 16]) + ',\n')
    f.write('};\n')
