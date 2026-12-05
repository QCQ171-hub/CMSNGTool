import sys, os
src, dst, sym = sys.argv[1], sys.argv[2], sys.argv[3]
data = open(src, 'rb').read()
lines = []
lines.append('// 自动生成：%s 的字节数组，供 exe 内嵌并在运行时释放' % os.path.basename(src))
lines.append('#pragma once')
lines.append('static const unsigned char k%s[] = {' % sym)
for i in range(0, len(data), 16):
    chunk = data[i:i+16]
    lines.append('    ' + ','.join('0x%02X' % b for b in chunk) + ',')
lines.append('};')
lines.append('static const unsigned int k%sSize = %d;' % (sym, len(data)))
open(dst, 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
print('%s -> %s (%d bytes, symbol k%s)' % (src, dst, len(data), sym))
