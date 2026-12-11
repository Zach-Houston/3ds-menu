"""gbacart: the GBA cartridge's front shell and back for the box view (devdocs/gba.md, "The box").

    python tools/boxtool/gbacart.py [--photos out/gba] [--out out/3ds/menu]

Reads <photos>/cart_shell.png (a straight-on photo of a GBA cartridge's front, cut out, its
label a transparent window) and <photos>/cart_back.png (its back, cut out, in the same 936 x 550
frame), and writes <out>/box/gba_cart.tex and <out>/box/gba_back.tex: 256 x 256 RGBA8 textures
with the picture (256 x 150) at the top left, boxtool's .tex format. The menu draws the
cartridge as a thin block with these as its front and back, the game's box front behind the
front's window. The photos are the user's: like the EmuMovies art they stay out of the
repository (out/ is ignored).
"""
import argparse
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, HERE)
from boxtool import write_tex  # noqa: E402

FRAME = (936, 550)          # the cut-outs' frame
WINDOW = (132, 126, 812, 479)  # the label's window in it (source/boxview.c GBA_WINDOW)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--photos', default=os.path.join(REPO, 'out', 'gba'))
    ap.add_argument('--out', default=os.path.join(REPO, 'out', '3ds', 'menu'))
    a = ap.parse_args()
    for src, dst in (('cart_shell.png', 'gba_cart.tex'), ('cart_back.png', 'gba_back.tex')):
        img = Image.open(os.path.join(a.photos, src)).convert('RGBA')
        if img.size != FRAME:
            sys.exit('%s is %dx%d, not %dx%d' % (src, img.size[0], img.size[1], *FRAME))
        path = os.path.join(a.out, 'box', dst)
        write_tex(path, img, (256, 256), alpha=True)
        print('wrote', os.path.normpath(path), os.path.getsize(path), 'bytes')


if __name__ == '__main__':
    main()
