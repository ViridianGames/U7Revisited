#!/usr/bin/env python3
"""Build Data/Lang/<lang>/names.txt from two copies of STATIC/TEXT.FLX.

TEXT.FLX holds the shape names (entries 0-1023) and misc names (1024+). The engine keeps
using the original entries internally (it compares names such as "rug" or "path"), so a
translated TEXT.FLX cannot simply replace it. Instead this writes one line per entry,
"original<TAB>translated", which U7Localization::ItemName uses when a name is shown.

The German release of Ultima VII stores umlauts with its own font codes (ucmap.DE_CHARS);
they are converted to UTF-8 here.

usage: item_names.py ORIGINAL_TEXT.FLX TRANSLATED_TEXT.FLX OUT_names.txt
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ucmap import DE_CHARS  # noqa: E402  font codes of the German release -> characters


def read_flx(path):
    data = open(path, 'rb').read()
    count = struct.unpack_from('<I', data, 84)[0]
    entries = []
    for i in range(count):
        offset, length = struct.unpack_from('<II', data, 128 + 8 * i)
        entries.append(data[offset:offset + length].split(b'\0')[0])
    return entries


def decode(raw):
    return ''.join(DE_CHARS.get(b, chr(b)) for b in raw)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    original, translated = read_flx(sys.argv[1]), read_flx(sys.argv[2])
    if len(original) != len(translated):
        sys.exit('entry counts differ: %d vs %d' % (len(original), len(translated)))
    table = {}
    for en, tr in zip(original, translated):
        en, tr = en.decode('latin-1'), decode(tr)
        if not en.strip() or not tr.strip() or en == tr:
            continue
        if any(c in en + tr for c in '\t\r\n') or en in table:
            continue  # the first entry wins when one name is used twice
        table[en] = tr
    with open(sys.argv[3], 'w', encoding='utf-8', newline='\n') as out:
        out.write('# original TEXT.FLX entry<TAB>translated entry\n')
        for en, tr in table.items():
            out.write('%s\t%s\n' % (en, tr))
    print('%d names written to %s' % (len(table), sys.argv[3]))


if __name__ == '__main__':
    main()
