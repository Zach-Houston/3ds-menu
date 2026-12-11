#!/usr/bin/env python3
"""avatartool: pictures for the 3DS menu's users (devdocs/users.md), as SAROO's avatartool.

    python tools/avatartool/avatartool.py <picture.png|jpg> [more...] [--out out/3ds/menu]

Each picture is cropped to its middle square, shrunk to 64x64 and written as
<out>/users/pictures/<its name>.tex (boxtool's .tex: RGB565, tiled for the GPU). Copy that
folder to the SD card's /3ds/menu/users/pictures/; each user picks theirs in the menu (Users,
START, Change picture). A transparent background turns into the menu's own colour.
"""
import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'tools', 'boxtool'))

from PIL import Image  # noqa: E402
from boxtool import write_tex  # noqa: E402

SIZE = 64
BACKGROUND = (0x1c, 0x23, 0x35)  # COL_BUTTON in source/ui.h


def picture(src):
    img = Image.open(src)
    if img.mode in ('RGBA', 'LA', 'P'):
        img = img.convert('RGBA')
        bg = Image.new('RGBA', img.size, BACKGROUND + (255,))
        img = Image.alpha_composite(bg, img)
    img = img.convert('RGB')
    side = min(img.width, img.height)
    left, top = (img.width - side) // 2, (img.height - side) // 2
    return img.crop((left, top, left + side, top + side)).resize((SIZE, SIZE), Image.LANCZOS)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('pictures', nargs='+', help='PNG or JPG files')
    ap.add_argument('--out', default=os.path.join(REPO, 'out', '3ds', 'menu'), help='becomes /3ds/menu on the SD card')
    a = ap.parse_args()
    out_dir = os.path.join(a.out, 'users', 'pictures')
    for src in a.pictures:
        # the menu keeps the name in users.txt (31 characters, no tabs)
        name = re.sub(r'[\t\r\n]', ' ', os.path.splitext(os.path.basename(src))[0])[:31].strip() or 'picture'
        dst = os.path.join(out_dir, name + '.tex')
        write_tex(dst, picture(src), (SIZE, SIZE))
        print(f'{src} -> {dst}')
    print(f'Copy {out_dir} to the SD card\'s /3ds/menu/users/pictures/')


if __name__ == '__main__':
    main()
