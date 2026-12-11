"""boxtool: EmuMovies box art -> the 3DS menu's art packs.

Matches each DS and GBA ROM to its picture in one or more EmuMovies sets per kind (zip, RAR or
folder; best set first; a set whose name says "Game Boy Advance" or "GBA" is for the .gba ROMs,
any other for the .nds ones), shrinks it to the texture the menu loads directly into the GPU, and packs each
kind into one file (one file because opening a file in a FAT folder of thousands is slow on the
3DS):

    <out>/box/front.pak   Boxes-2D           256x128 RGB565
    <out>/box/back.pak    Boxes-Back         256x128 RGB565
    <out>/box/spine.pak   Boxes-Spine        32x256 RGB565
    <out>/box/cart.pak    Game Media-2D      128x128 RGBA8 (transparent around the cartridge)
    <out>/box/gbacart.pak Game Media-2D, GBA 256x128 RGBA8 (--gbacarts: GBA cartridges are landscape)

    python boxtool.py --roms <SD>/roms/nds [--roms <SD>/roms/gba] --out ../../out/3ds/menu
        --fronts "Nintendo DS (Boxes-2D)(No-Intro)(EM 3.1).part1.rar" [--fronts ...]
        [--backs SET] [--spines SET] [--carts SET]
        [--match "ROM name=Set name"] [--dry-run] [--force]

Only the kinds given are made. Converted pictures are kept in out/cache/<kind> (--cache), so a
new run only converts new ROMs. A pack holds the pictures of the ROMs given with --roms: give the DS and the GBA folders (and
both systems' sets) together, or the other system's pictures are left out. Copy
<out> to the SD card's /3ds/menu. Needs Pillow; RAR sets need 7-Zip (7z.exe).

.tex format (one cover; read by source/art.c, format in source/art.h too):
    0   "MTX1"
    4   u16 texture width, u16 texture height (powers of two)
    8   u16 image width,   u16 image height   (the image sits at the texture's top left)
    12  u8 format (0 = RGB565, 1 = RGBA8), 3 zero bytes
    16  pixels: 8x8 tiles left to right, top to bottom; inside a tile, Morton order
        (x0 y0 x1 y1 x2 y2), as in a 3DS title's SMDH icon. RGB565 is a little-endian u16;
        RGBA8 is the bytes A, B, G, R.

.pak format (all little-endian):
    0   "MPK1", u32 entry count, 8 zero bytes
    16  entries sorted by hash: u64 FNV-1a 64 of the ROM's art name (UTF-8), u32 offset of its
        .tex in the pack, u32 size
    ... the .tex files

A ROM's art name (the packs' hash, box/zoom/<letter>/<name>.zm, box/manual/<letter>/<name>.man: bucket()): a DS ROM's file
name without ".nds", a GBA ROM's with ".gba" kept (rom_id). 149 names are both a DS and a GBA
ROM ("Bookworm (USA)"); named alike, one system's art went to both (2026-12-01).
"""
import argparse
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

try:
    from PIL import Image
except ImportError:
    sys.exit('boxtool needs Pillow: python -m pip install pillow')

# kind: (option, texture size, alpha). Sizes as source/art.c's `kinds`; change them together.
KINDS = {
    'front': ('fronts', (256, 128), False),  # the carousel's chosen box is about 140 x 124 on screen
    'back': ('backs', (256, 128), False),
    'spine': ('spines', (32, 256), False),   # a 138 x 1000 spine becomes 32 x 232
    'cart': ('carts', (128, 128), True),     # a 517 x 564 cartridge becomes 117 x 128
    'gbacart': ('gbacarts', (256, 128), True),  # GBA: a 1000 x 574 cartridge becomes 223 x 128
}
IMAGE_EXTS = ('.png', '.jpg', '.jpeg')
SEVEN_ZIP = [r'C:\Program Files\7-Zip\7z.exe', r'C:\Program Files (x86)\7-Zip\7z.exe', '7z', '7zz']

# ---------------------------------------------------------------- sources


def find_7z():
    for p in SEVEN_ZIP:
        if os.path.isabs(p) and os.path.exists(p):
            return p
        if not os.path.isabs(p) and shutil.which(p):
            return shutil.which(p)
    sys.exit('RAR sets need 7-Zip (7z.exe); install it or extract the set to a folder')


def set_platform(label):
    """'gba' for an EmuMovies set of the Game Boy Advance (by its name), else 'ds'."""
    low = label.lower()
    return 'gba' if 'advance' in low or re.search(r'\bgba\b', low) else 'ds'


class Source:
    """One art set: a folder, a zip, or a RAR (its first part). exts: the files it lists."""

    def __init__(self, path, exts=IMAGE_EXTS):
        self.path = path
        self.label = os.path.basename(path.rstrip('/\\'))
        self.plat = set_platform(path)
        self.kind = 'dir' if os.path.isdir(path) else os.path.splitext(path)[1].lower()
        self.files = {}  # stem -> name inside the source
        if self.kind == 'dir':
            for root, _, names in os.walk(path):
                for n in names:
                    if n.lower().endswith(exts):
                        self.files.setdefault(os.path.splitext(n)[0], os.path.join(root, n))
        elif self.kind == '.zip':
            self.zip = zipfile.ZipFile(path)
            for n in self.zip.namelist():
                if n.lower().endswith(exts):
                    self.files.setdefault(os.path.splitext(os.path.basename(n))[0], n)
        elif self.kind == '.rar':
            self.seven = find_7z()
            out = subprocess.run([self.seven, 'l', '-slt', '-ba', path], capture_output=True,
                                 text=True, encoding='utf-8', errors='replace').stdout
            for line in out.splitlines():
                if line.startswith('Path = '):
                    n = line[7:]
                    if n.lower().endswith(exts):
                        base = n.replace('\\', '/').rsplit('/', 1)[-1]
                        self.files.setdefault(os.path.splitext(base)[0], n)
            self._tmp = None
        else:
            sys.exit(f'{path}: not a folder, zip or rar')

    def read(self, stem):
        name = self.files[stem]
        if self.kind == 'dir':
            with open(name, 'rb') as f:
                return f.read()
        if self.kind == '.zip':
            return self.zip.read(name)
        return subprocess.run([self.seven, 'e', '-so', self.path, name], capture_output=True).stdout

    def open(self, stem):
        return Image.open(io.BytesIO(self.read(stem)))


# ---------------------------------------------------------------- matching

TAG = re.compile(r'\s*[\(\[][^\)\]]*[\)\]]')
REGIONS = ('USA', 'Europe', 'Japan', 'World', 'Australia', 'Korea', 'France', 'Germany',
           'Spain', 'Italy', 'Netherlands', 'Sweden', 'China')


def title_key(name):
    """'Legend of Zelda, The - Spirit Tracks (USA) (En,Fr)' -> 'legendofzeldathespirittracks'"""
    t = TAG.sub('', name).lower()
    t = re.sub(r',\s*the\b', ' the', t)
    return re.sub(r'[^a-z0-9]', '', t)


def regions(name):
    tags = ' '.join(re.findall(r'\(([^)]*)\)', name))
    return {r for r in REGIONS if r in tags}


EUROPEAN = {'Europe', 'France', 'Germany', 'Spain', 'Italy', 'Netherlands', 'Sweden', 'Australia'}


def region_rank(other, reg):
    """How good another release's art is for a ROM of the regions reg, lowest best: its own
    region; then (a European ROM) Europe; then the US release, the European one, the Japanese
    one (the user's rule, 2026-11-28: a European game without a case uses the US one, then the
    Japanese one); then anything else."""
    r = regions(other)
    if reg and r & reg:
        return 0
    order = (['Europe'] if reg & EUROPEAN else []) + ['USA', 'Europe', 'Japan']
    for i, x in enumerate(order):
        if x in r:
            return 1 + i
    return 9


# Game codes of the ROMs (main() fills them): "ATRE" etc. The first three letters are the game,
# the last its release (E USA, P Europe, J Japan...), so releases with different titles
# (Trace Memory (USA) and Another Code - Two Memories (Europe): AKDE, AKDP) are found together.
ROM_CODE = {}   # ROM name -> code
BY_GAME = {}    # system and first three letters ("ds:ATR") -> ROM names
ROM_PLAT = {}   # ROM name -> 'ds' or 'gba' (its extension)


def rom_id(stem, ext):
    """A ROM's art name: the DS file name without ".nds", a GBA one's with ".gba" (the menu's
    game_art_name(); a DS and a GBA ROM may share a name)."""
    return stem + '.gba' if ext.lower() == '.gba' else stem


def bucket(name):
    """The subfolder a zoom or manual goes in, by its name's first letter (a-z, "0" for a digit,
    "_" else; the menu's bucket_of()): the 3DS's file system can't open files added late to a
    folder of thousands (0xC8A04573), so box/zoom and box/manual are split up."""
    c = name[:1].lower()
    return c if 'a' <= c <= 'z' else '0' if c.isdigit() and c.isascii() else '_'


def rom_name(rid):
    """The ROM's No-Intro name, as the sets name their pictures."""
    return rid[:-4] if rid.endswith('.gba') else rid


def find_title(want, sources):
    """The same title in the sets, the best release first (region_rank), or None."""
    key, reg = title_key(want), regions(want)
    best = None
    for si, s in enumerate(sources):
        if not hasattr(s, 'by_key'):  # title key -> names, built once per set
            s.by_key = {}
            for other in sorted(s.files):
                s.by_key.setdefault(title_key(other), []).append(other)
        for other in s.by_key.get(key, ()):
            rank = (region_rank(other, reg), si)
            if best is None or rank < best[0]:
                best = (rank, s, other)
    return (best[1], best[2]) if best else None


def find_art(stem, sources, matches):
    """(source, stem in that source, how) or None. Exact name first; then the same title, its
    own region first, then USA, Europe, Japan (region_rank); then another release of the same
    game by its game code (a title of its own in another region), in the same order."""
    want = matches.get(rom_name(stem), rom_name(stem))   # stem: the ROM's art name (rom_id)
    plat = ROM_PLAT.get(stem, 'ds')
    sources = [s for s in sources if s.plat == plat]   # a GBA ROM never gets a DS game's box
    for s in sources:
        if want in s.files:
            return s, want, 'exact' if want == stem else 'match'
    hit = find_title(want, sources)
    if hit:
        return hit[0], hit[1], 'near'
    code = ROM_CODE.get(stem, '')
    reg = regions(want)
    for sib in sorted(BY_GAME.get(plat + ':' + code[:3], ()), key=lambda o: (region_rank(rom_name(o), reg), o)):
        if sib == stem:
            continue
        sib = rom_name(sib)
        for s in sources:
            if sib in s.files:
                return s, sib, 'code'
        hit = find_title(sib, sources)
        if hit:
            return hit[0], hit[1], 'code'
    return None


# ---------------------------------------------------------------- textures


def morton_table(w, h):
    """Index in the tiled texture for each pixel, in row-major order from the top left."""
    idx = []
    tiles_x = w // 8
    for y in range(h):
        for x in range(w):
            tile = (y >> 3) * tiles_x + (x >> 3)
            m = ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
                 ((x & 4) << 2) | ((y & 4) << 3))
            idx.append(tile * 64 + m)
    return idx


_tables = {}


def write_tex(path, img, tex_size, alpha=False):
    tw, th = tex_size
    img = img.convert('RGBA' if alpha else 'RGB')
    scale = min(tw / img.width, th / img.height)
    iw, ih = max(1, round(img.width * scale)), max(1, round(img.height * scale))
    img = img.resize((iw, ih), Image.LANCZOS)
    canvas = Image.new(img.mode, (tw, th))
    canvas.paste(img, (0, 0))
    # Repeat the last row and column into the padding so linear filtering doesn't bleed black.
    if iw < tw:
        canvas.paste(img.crop((iw - 1, 0, iw, ih)).resize((tw - iw, ih)), (iw, 0))
    if ih < th:
        canvas.paste(canvas.crop((0, ih - 1, tw, ih)).resize((tw, th - ih)), (0, ih))
    table = _tables.setdefault((tw, th), morton_table(tw, th))
    px = canvas.tobytes()
    if alpha:
        out = bytearray(tw * th * 4)
        for i, dst in enumerate(table):
            r, g, b, a = px[i * 4:i * 4 + 4]
            out[dst * 4:dst * 4 + 4] = bytes((a, b, g, r))
    else:
        out = bytearray(tw * th * 2)
        for i, dst in enumerate(table):
            r, g, b = px[i * 3], px[i * 3 + 1], px[i * 3 + 2]
            struct.pack_into('<H', out, dst * 2, ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.part'
    with open(tmp, 'wb') as f:
        f.write(b'MTX1' + struct.pack('<HHHHB3x', tw, th, iw, ih, 1 if alpha else 0))
        f.write(out)
    os.replace(tmp, path)


# ---------------------------------------------------------------- main


def fnv64(name):
    h = 0xcbf29ce484222325
    for b in name.encode('utf-8'):
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def write_pak(path, items):
    """items: [(ROM stem, .tex file)]"""
    entries = {}
    for stem, tex in items:
        h = fnv64(stem)
        if h in entries and entries[h][0] != stem:
            sys.exit(f'hash clash: {stem} / {entries[h][0]}')
        entries[h] = (stem, tex)
    order = sorted(entries)
    off = 16 + 16 * len(order)
    index, sizes = bytearray(), []
    for h in order:
        size = os.path.getsize(entries[h][1])
        index += struct.pack('<QII', h, off, size)
        off += size
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.part'
    with open(tmp, 'wb') as f:
        f.write(b'MPK1' + struct.pack('<I8x', len(order)))
        f.write(index)
        for h in order:
            with open(entries[h][1], 'rb') as t:
                shutil.copyfileobj(t, f)
    os.replace(tmp, path)
    return len(order), off


def find_roms(folder, paths=None):
    roms = []
    for root, dirs, names in os.walk(folder):
        dirs[:] = [d for d in dirs if not d.startswith(('.', '_'))]
        for n in names:
            ext = os.path.splitext(n)[1].lower()
            if ext in ('.nds', '.gba'):
                roms.append(rom_id(os.path.splitext(n)[0], ext))
                ROM_PLAT[roms[-1]] = 'gba' if ext == '.gba' else 'ds'
                if paths is not None:
                    paths.setdefault(roms[-1], os.path.join(root, n))
    return sorted(set(roms), key=str.lower)


def read_codes(paths, cache):
    """ROM_CODE and BY_GAME from the ROMs' headers (the game code at 0x0C of a DS ROM, 0xAC of a
    GBA one), cached by name, size and time in <cache>/codes.json (the ROMs are only read)."""
    import json
    path = os.path.join(cache, 'codes.json')
    known = {}
    if os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            known = json.load(f)
    for stem, p in paths.items():
        st = os.stat(p)
        key = '%s|%d|%d' % (os.path.basename(p), st.st_size, int(st.st_mtime))
        code = known.get(key)
        if code is None:
            with open(p, 'rb') as f:
                f.seek(0xAC if ROM_PLAT.get(stem) == 'gba' else 0x0C)
                raw = f.read(4)
            code = raw.decode('ascii', 'replace') if len(raw) == 4 else ''
            if not re.fullmatch(r'[A-Z0-9]{4}', code) or code in ('NTRJ', '####'):
                code = ''
            known[key] = code
        if code:
            ROM_CODE[stem] = code
            BY_GAME.setdefault(ROM_PLAT.get(stem, 'ds') + ':' + code[:3], []).append(stem)
    os.makedirs(cache, exist_ok=True)
    with open(path + '.part', 'w', encoding='utf-8') as f:
        json.dump(known, f)
    os.replace(path + '.part', path)


def load_sources(path):
    """Which picture each cached conversion was made from ({ROM name: "set|name"}), so a ROM
    whose best match changed (a better release found) is converted again."""
    import json
    if os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            return json.load(f)
    return {}


def save_sources(path, data):
    import json
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + '.part', 'w', encoding='utf-8') as f:
        json.dump(data, f, ensure_ascii=False, indent=0)
    os.replace(path + '.part', path)


DEFAULT_CACHE = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                              '..', '..', 'out', 'cache'))


def make_pack(kind, sets, roms, matches, a):
    _, size, alpha = KINDS[kind]
    sources = [Source(p) for p in sets]
    for s in sources:
        print(f'  {s.label}: {len(s.files)} images')
    cache = os.path.join(a.cache, kind)
    made_from = load_sources(os.path.join(cache, 'sources.json'))
    packed, missing, changed = [], 0, 0
    for stem in roms:
        hit = find_art(stem, sources, matches)
        if not hit:
            print(f'  MISSING {kind}  {stem}')
            missing += 1
            continue
        src, name, how = hit
        note = '' if how == 'exact' else f'  <- {name} ({how})'
        tex = os.path.join(cache, stem + '.tex')
        # made before sources.json: an exact match can't have changed, anything else may have
        was = made_from.get(stem, name if how == 'exact' else None)
        if not os.path.exists(tex) or a.force or was != name:
            print(f'  {kind}  {stem}  [{src.label}]{note}')
            changed += os.path.exists(tex)
            if not a.dry_run:
                write_tex(tex, src.open(name), size, alpha)
                made_from[stem] = name
        packed.append((stem, tex))
    if not a.dry_run:
        save_sources(os.path.join(cache, 'sources.json'), made_from)
    print(f'{kind}: {len(packed)} of {len(roms)}, {missing} missing, {changed} converted again')
    if not a.dry_run:
        pak = os.path.join(a.out, 'box', kind + '.pak')
        n, total = write_pak(pak, packed)
        print(f'{pak}: {n} pictures, {total / 1048576:.0f} MB')


MAN_PX_PER_PT = 1.72  # a 595 x 298 pt spread -> 1024 x 512: 7 pt print about 12 px tall
MAN_MAX = 1024        # the 3DS's largest texture side
MAN_QUALITY = 80


def write_manual(path, pdf_bytes):
    """A manual PDF -> a .man: each PDF page (a scanned sheet: the cover, or a two-page spread)
    as a baseline JPEG the 3DS decodes when it's turned to. Format in source/manual.h."""
    import pymupdf
    doc = pymupdf.open(stream=pdf_bytes, filetype='pdf')
    sheets = []
    for page in doc:
        r = page.rect
        zoom = min(MAN_PX_PER_PT, MAN_MAX / r.width, MAN_MAX / r.height)
        pix = page.get_pixmap(matrix=pymupdf.Matrix(zoom, zoom), alpha=False)
        img = Image.frombytes('RGB', (pix.width, pix.height), pix.samples)
        if img.width > MAN_MAX or img.height > MAN_MAX:  # rounding
            img = img.crop((0, 0, min(img.width, MAN_MAX), min(img.height, MAN_MAX)))
        buf = io.BytesIO()
        img.save(buf, 'JPEG', quality=MAN_QUALITY, optimize=True)  # baseline: faster to decode
        pages = 2 if img.width >= 1.5 * img.height else 1           # a spread or a single page
        sheets.append((buf.getvalue(), img.width, img.height, pages, 0))
    if not sheets:
        return False
    write_sheets(path, sheets)
    return True


SHEET_PAGE, SHEET_FRONT, SHEET_BACK, SHEET_CART = 0, 1, 2, 3


def write_sheets(path, sheets):
    """sheets: [(jpeg bytes, width, height, pages, kind)] -> a .man (or .zm) file, format in
    source/manual.h. kind: SHEET_PAGE for a manual's sheets, else what the picture is."""
    off = 16 + 16 * len(sheets)
    index, data = bytearray(), bytearray()
    for jpg, w, h, pages, kind in sheets:
        index += struct.pack('<IIHHBB2x', off + len(data), len(jpg), w, h, pages, kind)
        data += jpg
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.part'
    with open(tmp, 'wb') as f:
        f.write(b'MMN1' + struct.pack('<HH8x', len(sheets), sum(s[3] for s in sheets)))
        f.write(index)
        f.write(data)
    os.replace(tmp, path)


ZOOM_QUALITY = 85
ZOOM_BG = (0x14, 0x19, 0x25)  # the menu's background, behind a cartridge's transparent edges


def make_zoom(a, roms, matches):
    """<out>/box/zoom/<letter>/<ROM name>.zm (bucket()): the front, back and cartridge at up to 1024 px, for the
    box view's zoom (the manual reader shows them). From the --fronts, --backs, --carts and
    --gbacarts sets (find_art keeps each ROM to its own system's sets)."""
    kinds = [(SHEET_FRONT, a.fronts), (SHEET_BACK, a.backs), (SHEET_CART, a.carts + a.gbacarts)]
    sources = {k: [Source(p) for p in sets] for k, sets in kinds if sets}
    out_dir = os.path.join(a.out, 'box', 'zoom')
    record = os.path.join(a.cache, 'zoom-sources.json')
    made_from = load_sources(record)
    done = total = 0
    for stem in roms:
        dst = os.path.join(out_dir, bucket(stem), stem + '.zm')
        hits = [(k, find_art(stem, sources[k], matches)) for k, _ in kinds if k in sources]
        hits = [(k, h) for k, h in hits if h]
        if not hits:
            continue
        what = '|'.join(f'{k}:{h[1]}' for k, h in hits)
        # made before the record: one from the ROM's own pictures can't have changed
        exact = all(h[2] == 'exact' for _, h in hits)
        if not os.path.exists(dst) or a.force or made_from.get(stem, what if exact else None) != what:
            made_from[stem] = what
            if a.dry_run:
                done += 1
                continue
            sheets = []
            for k, (src, name, how) in hits:
                img = src.open(name)
                if img.mode in ('RGBA', 'LA', 'P'):
                    img = img.convert('RGBA')
                    bg = Image.new('RGBA', img.size, ZOOM_BG + (255,))
                    img = Image.alpha_composite(bg, img)
                img = img.convert('RGB')
                if img.width > MAN_MAX or img.height > MAN_MAX:
                    img.thumbnail((MAN_MAX, MAN_MAX), Image.LANCZOS)
                buf = io.BytesIO()
                img.save(buf, 'JPEG', quality=ZOOM_QUALITY, optimize=True)
                sheets.append((buf.getvalue(), img.width, img.height, 1, k))
            write_sheets(dst, sheets)
            print(f'  zoom  {stem}  ({", ".join(("front", "back", "cart")[k - 1] for k, _ in hits)})')
        if os.path.exists(dst):
            total += os.path.getsize(dst)
        done += 1
    if not a.dry_run:
        save_sources(record, made_from)
    print(f'zoom: {done} of {len(roms)}; {total / 1048576:.0f} MB in {out_dir}')


def make_manuals(sets, roms, matches, a):
    """<out>/box/manual/<letter>/<ROM name>.man (bucket()) for each ROM with a manual: named by the ROM, so the
    files for the ROMs on the SD card can be copied on their own."""
    sources = [Source(p, ('.pdf',)) for p in sets]
    for s in sources:
        print(f'  {s.label}: {len(s.files)} manuals')
    cache = os.path.join(a.cache, 'manual')  # one per manual, by the manual's name
    out_dir = os.path.join(a.out, 'box', 'manual')
    done, missing, total = 0, 0, 0
    for stem in roms:
        hit = find_art(stem, sources, matches)
        if not hit:
            missing += 1
            continue
        src, name, how = hit
        conv = os.path.join(cache, name + '.man')
        if not os.path.exists(conv) or a.force:
            print(f'  manual  {name}  [{src.label}]')
            if a.dry_run:
                done += 1
                continue
            try:
                if not write_manual(conv, src.read(name)):
                    print(f'  EMPTY  {name}')
                    continue
            except Exception as e:  # a damaged PDF: skip it, keep going
                print(f'  FAILED  {name}: {e}')
                continue
        if a.dry_run:
            done += 1
            continue
        dst = os.path.join(out_dir, bucket(stem), stem + '.man')
        if not os.path.exists(dst) or os.path.getsize(dst) != os.path.getsize(conv) or a.force:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(conv, dst)
        total += os.path.getsize(dst)
        note = '' if how == 'exact' else f'  <- {name} ({how})'
        print(f'  {stem}{note}')
        done += 1
    print(f'manuals: {done} of {len(roms)}, {missing} without one; {total / 1048576:.0f} MB in {out_dir}')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--roms', required=True, action='append', help='folder of .nds and .gba files (repeatable)')
    ap.add_argument('--out', required=True, help='becomes /3ds/menu on the SD card')
    for kind, (opt, size, _) in KINDS.items():
        ap.add_argument('--' + opt, action='append', default=[],
                        help=f'{kind} set, best first (repeatable): {size[0]}x{size[1]} textures')
    ap.add_argument('--manuals', action='append', default=[],
                    help='Game Manuals set (PDFs), best first (repeatable): box/manual/<letter>/<ROM>.man; needs PyMuPDF')
    ap.add_argument('--zoom', action='store_true',
                    help='also box/zoom/<letter>/<ROM>.zm: front, back, cartridge at up to 1024 px (from the sets above)')
    ap.add_argument('--cache', default=DEFAULT_CACHE, help=f'converted pictures (default {DEFAULT_CACHE})')
    ap.add_argument('--match', action='append', default=[], metavar='ROM=SET',
                    help="look a ROM up under another name in the sets")
    ap.add_argument('--dry-run', action='store_true', help='only print the matches')
    ap.add_argument('--force', action='store_true', help='convert again even if cached')
    a = ap.parse_args()

    paths = {}
    roms = sorted({r for d in a.roms for r in find_roms(d, paths)}, key=str.lower)
    if not roms:
        sys.exit('no .nds or .gba files found')
    read_codes(paths, a.cache)
    matches = dict(m.split('=', 1) for m in a.match)
    print(f'{len(roms)} ROMs')
    for kind, (opt, _, _) in KINDS.items():
        sets = getattr(a, opt)
        if sets:
            make_pack(kind, sets, roms, matches, a)
    if a.manuals:
        make_manuals(a.manuals, roms, matches, a)
    if a.zoom:
        make_zoom(a, roms, matches)


if __name__ == '__main__':
    main()
