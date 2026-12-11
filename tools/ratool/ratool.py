#!/usr/bin/env python3
"""ratool: RetroAchievements sets for the DS and GBA games of the 3DS menu (devdocs/achievements.md).

    python tools/ratool/ratool.py --roms <folder of .nds/.gba> [--user NAME] [--out out/3ds/menu]
    python tools/ratool/ratool.py --roms <folder> --hash-only     # which ROMs RA knows (no login)

For every ROM: RA's hash (for the DS rcheevos's rc_hash_nintendo_ds: the MD5 of the header's
first 0x160 bytes, the ARM9 and ARM7 code and the 0xA00 bytes of icon and titles; for the GBA the
MD5 of the whole file) and RA's public hash library for that console say which game it is. For each game with a set (only those, and only a hash RA has
registered: RA's own rule), RA's connect API (what emulators use; a login, asked for once and
kept for this run only) gives the achievements with their conditions, and writes into
<out>/ra/, named like the ROM:

  <ROM>.txt   the set: "RA1", a "game" line, an "ach" line per achievement (SAROO's format:
              id, points, type, badge, title, description, conditions; tab-separated)
  <ROM>.lean  the set compiled for the engine (tools/ralean, run in WSL): the DS's ARM7 module,
              or the menu itself for a GBA game (gba.c)
  <ROM>.bdg   the badges: "BDG1", u32 count, u16 32, u16 32, u32 0, count u32 ids, then each
              achievement's 32x32 RGB565 texture (tiled as boxtool's) and its locked one

Copy only your games' files to the SD card's /3ds/menu/ra/ (the menu reads them by the ROM's
name). The cache (patch data, pictures, hashes) is in out/cache/ra. Achievements are kept on the
card only: nothing is sent to RetroAchievements.
"""
import argparse
import concurrent.futures
import getpass
import hashlib
import http.client
import io
import json
import os
import re
import struct
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'tools', 'boxtool'))

RA_DOREQUEST = 'https://retroachievements.org/dorequest.php'
RA_HASHLIB = RA_DOREQUEST + '?r=hashlibrary&c=%d'
RA_GAMES = RA_DOREQUEST + '?r=officialgameslist&c=%d'
RA_FLAG_CORE = 3               # an achievement's Flags: 3 official, 5 unofficial
RA_SYNTHETIC_ID = 101000000    # the server's own "Warning: Unknown Emulator" and the like
RA_MEDIA = 'https://media.retroachievements.org'
RA_BADGE = RA_MEDIA + '/Badge/%s.png'
RA_BADGE_LOCK = RA_MEDIA + '/Badge/%s_lock.png'
USER_AGENT = '3ds-menu-ratool/1.0'
API_PACE = 0.6
MEDIA_PACE = 0.05
MEDIA_THREADS = 6
BADGE = 32


# ------------------------------------------------------------------------------- the DS hash

def ds_hash(path):
    """rcheevos's rc_hash_nintendo_ds(), or None if it isn't a DS ROM it would hash."""
    with open(path, 'rb') as f:
        header = f.read(512)
        if len(header) < 512:
            return None
        offset = 0
        if (header[0:4] == b'\x2e\x00\x00\xea' and header[0xB0:0xB4] == b'\x44\x46\x96\x00'):
            offset = 512                              # a SuperCard header
            f.seek(512)
            header = f.read(512)
        arm9_addr, = struct.unpack_from('<I', header, 0x20)
        arm9_size, = struct.unpack_from('<I', header, 0x2C)
        arm7_addr, = struct.unpack_from('<I', header, 0x30)
        arm7_size, = struct.unpack_from('<I', header, 0x3C)
        icon_addr, = struct.unpack_from('<I', header, 0x68)
        if arm9_size + arm7_size > 16 * 1024 * 1024:
            return None
        md5 = hashlib.md5()
        md5.update(header[:0x160])
        f.seek(arm9_addr + offset)
        md5.update(f.read(arm9_size).ljust(arm9_size, b'\0')[:arm9_size] if arm9_size else b'')
        f.seek(arm7_addr + offset)
        md5.update(f.read(arm7_size).ljust(arm7_size, b'\0')[:arm7_size] if arm7_size else b'')
        f.seek(icon_addr + offset)
        icon = f.read(0xA00)
        md5.update(icon.ljust(0xA00, b'\0'))
        return md5.hexdigest()


def file_md5(path):
    """rcheevos's hash for the GBA (and most cartridge consoles): the MD5 of the whole file."""
    md5 = hashlib.md5()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            md5.update(block)
    return md5.hexdigest()


# extension: (RA console id, hash, ralean's console)
CONSOLES = {'.nds': (18, ds_hash, 'ds'), '.gba': (5, file_md5, 'gba')}


def console_of(path):
    return CONSOLES[os.path.splitext(path)[1].lower()]


def hashes(roms, cache):
    """{ROM stem: hash} for [(stem, path)], cached by size and time."""
    path = os.path.join(cache, 'hashes.json')
    known = {}
    if os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            known = json.load(f)
    out, fresh = {}, 0
    for i, (stem, p) in enumerate(roms):
        st = os.stat(p)
        key = '%s|%d|%d' % (os.path.basename(p), st.st_size, int(st.st_mtime))
        h = known.get(key)
        if h is None:
            h = console_of(p)[1](p) or ''
            known[key] = h
            fresh += 1
            if fresh % 200 == 0:
                print('  hashed %d of %d' % (i + 1, len(roms)), flush=True)
                save_json(path, known)
        if h:
            out[stem] = h
    save_json(path, known)
    return out


def save_json(path, data):
    tmp = path + '.part'
    with open(tmp, 'w', encoding='utf-8') as f:
        json.dump(data, f)
    os.replace(tmp, path)


# ------------------------------------------------------------------------------- RA

class RA:
    def __init__(self, cache, user=None, force=False):
        self.cache, self.user, self.force = cache, user, force
        self.token = None
        self.last = 0.0
        os.makedirs(cache, exist_ok=True)

    def _pace(self, gap=API_PACE):
        wait = self.last + gap - time.time()
        if wait > 0:
            time.sleep(wait)

    def _get(self, url, binary=False, gap=API_PACE):
        self._pace(gap)
        req = urllib.request.Request(url, headers={'User-Agent': USER_AGENT})
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                data = r.read()
        finally:
            self.last = time.time()
        return data if binary else data.decode('utf-8')

    def _post(self, params):
        self._pace()
        body = urllib.parse.urlencode(params).encode('utf-8')
        req = urllib.request.Request(RA_DOREQUEST, data=body, headers={
            'User-Agent': USER_AGENT, 'Content-Type': 'application/x-www-form-urlencoded'})
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                data = r.read().decode('utf-8')
        finally:
            self.last = time.time()
        reply = json.loads(data)
        if not reply.get('Success', False):
            raise RuntimeError(reply.get('Error') or 'RA refused the request')
        return data

    def _cached(self, name, fetch, days=None):
        path = os.path.join(self.cache, name)
        if os.path.exists(path) and not self.force:
            if days is None or time.time() - os.path.getmtime(path) < days * 86400:
                with open(path, encoding='utf-8') as f:
                    return f.read()
        data = fetch() if callable(fetch) else self._get(fetch)
        with open(path + '.part', 'w', encoding='utf-8') as f:
            f.write(data)
        os.replace(path + '.part', path)
        return data

    def hash_library(self, console):
        data = json.loads(self._cached('hashlib%d.json' % console, RA_HASHLIB % console, days=7))
        return {k.lower(): int(v) for k, v in data.get('MD5List', {}).items()}

    def games_with_sets(self, console):
        data = json.loads(self._cached('games%d.json' % console, RA_GAMES % console, days=7))
        return {int(k): v for k, v in data.get('Response', {}).items()}

    def cached_game(self, gid):
        return os.path.exists(os.path.join(self.cache, 'patch_%d.json' % gid)) and not self.force

    def login(self, password):
        reply = json.loads(self._post({'r': 'login2', 'u': self.user, 'p': password}))
        self.token = reply.get('Token')
        if not self.token:
            raise RuntimeError('RA gave no token')

    def game(self, gid):
        def fetch():
            if not self.token:
                raise RuntimeError('not logged in')
            return self._post({'r': 'patch', 'u': self.user, 't': self.token, 'g': gid})
        patch = json.loads(self._cached('patch_%d.json' % gid, fetch)).get('PatchData') or {}
        if 'Achievements' not in patch:
            raise RuntimeError('no achievements in the reply for game %d' % gid)
        return patch

    def prefetch_badges(self, names):
        """Fetch the badges (and locked forms) not yet in the cache, MEDIA_THREADS at a time,
        each thread keeping its connection open: a new HTTPS connection per picture was most of
        the time."""
        todo = []
        for n in dict.fromkeys(names):
            if n in ('', '-', '0'):
                continue
            for name, url in (('badge_%s.png' % n, RA_BADGE % n),
                              ('badge_%s_lock.png' % n, RA_BADGE_LOCK % n)):
                if self.force or not os.path.exists(os.path.join(self.cache, name)):
                    todo.append((name, url))
        if not todo:
            return
        local = threading.local()

        def get(item):
            name, url = item
            path = urllib.parse.urlsplit(url).path
            for attempt in range(3):
                conn = getattr(local, 'conn', None)
                if conn is None:
                    conn = local.conn = http.client.HTTPSConnection(
                        urllib.parse.urlsplit(RA_MEDIA).netloc, timeout=60)
                try:
                    conn.request('GET', path, headers={'User-Agent': USER_AGENT})
                    r = conn.getresponse()
                    data = r.read()
                except (OSError, http.client.HTTPException):
                    conn.close()
                    local.conn = None
                    if attempt == 2:
                        raise
                    time.sleep(1 + attempt)
                    continue
                if r.status == 404:
                    data = b''
                elif r.status != 200:
                    if attempt == 2:
                        raise RuntimeError('%s: HTTP %d' % (url, r.status))
                    time.sleep(1 + attempt)
                    continue
                tmp = os.path.join(self.cache, name + '.part')
                with open(tmp, 'wb') as f:
                    f.write(data)
                os.replace(tmp, os.path.join(self.cache, name))
                return

        with concurrent.futures.ThreadPoolExecutor(MEDIA_THREADS) as pool:
            for _ in pool.map(get, todo):
                pass

    def picture(self, name, url):
        path = os.path.join(self.cache, name)
        if os.path.exists(path) and not self.force:
            with open(path, 'rb') as f:
                return f.read()
        try:
            data = self._get(url, binary=True, gap=MEDIA_PACE)
        except urllib.error.HTTPError as e:
            if e.code != 404:
                raise
            data = b''
        with open(path, 'wb') as f:
            f.write(data)
        return data


def official(achievements):
    return [a for a in achievements
            if a.get('MemAddr') and int(a.get('Flags', RA_FLAG_CORE)) == RA_FLAG_CORE
            and int(a.get('ID', 0)) < RA_SYNTHETIC_ID]


# ------------------------------------------------------------------------------- the files

def clean(s):
    return re.sub(r'[\t\r\n]+', ' ', str(s or '')).strip()


def write_set(path, gid, title, achievements):
    points = sum(int(a.get('Points', 0)) for a in achievements)
    lines = ['RA1', 'game\t%d\t%s\t%d\t%d' % (gid, clean(title), len(achievements), points)]
    for a in achievements:
        lines.append('ach\t%d\t%d\t%s\t%s\t%s\t%s\t%s' % (
            int(a['ID']), int(a.get('Points', 0)), clean(a.get('Type') or '-') or '-',
            clean(a.get('BadgeName') or '-'), clean(a.get('Title')), clean(a.get('Description')),
            clean(a['MemAddr'])))
    with open(path + '.part', 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    os.replace(path + '.part', path)


def wsl_path(p):
    p = os.path.abspath(p)
    return '/mnt/%s%s' % (p[0].lower(), p[2:].replace('\\', '/'))


def compile_set(txt, lean, console):
    """tools/ralean in WSL: its one-line report (or the error)."""
    exe = os.path.join(REPO, 'out', 'ra', 'ralean')
    if not os.path.exists(exe):
        return 'error: build tools/ralean first (tools/ralean/build.sh)'
    cmd = [exe, txt, lean, '--' + console] if os.name != 'nt' else \
        ['wsl', '-d', 'Ubuntu', '--exec', wsl_path(exe), wsl_path(txt), wsl_path(lean), '--' + console]
    # (--exec, not --: no shell in between, so a name like "Mega Microgame$!" stays as it is)
    r = subprocess.run(cmd, capture_output=True, text=True)
    return (r.stdout.strip() or r.stderr.strip() or 'error %d' % r.returncode)


def badge_tex(data, locked_from=None):
    """A 32x32 tiled RGB565 texture of a badge (the locked form greyed from the normal one when
    RA has none), or a plain dark square."""
    from PIL import Image
    from boxtool import morton_table
    img = None
    if data:
        try:
            img = Image.open(io.BytesIO(data)).convert('RGB').resize((BADGE, BADGE), Image.LANCZOS)
        except Exception:
            img = None
    if img is None and locked_from is not None:
        img = locked_from.convert('L').point(lambda v: int(v * 0.45)).convert('RGB')
    if img is None:
        img = Image.new('RGB', (BADGE, BADGE), (0x2a, 0x30, 0x40))
    table = morton_table(BADGE, BADGE)
    px = img.tobytes()
    out = bytearray(BADGE * BADGE * 2)
    for i, dst in enumerate(table):
        r, g, b = px[i * 3], px[i * 3 + 1], px[i * 3 + 2]
        struct.pack_into('<H', out, dst * 2, ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return bytes(out), img


def write_badges(path, ra, achievements):
    ids, texs = [], []
    ra.prefetch_badges([str(a.get('BadgeName') or '') for a in achievements])
    for a in achievements:
        name = str(a.get('BadgeName') or '')
        data = ra.picture('badge_%s.png' % name, RA_BADGE % name) if name not in ('', '-', '0') else b''
        tex, img = badge_tex(data)
        lock = ra.picture('badge_%s_lock.png' % name, RA_BADGE_LOCK % name) if data else b''
        ltex, _ = badge_tex(lock, locked_from=img)
        ids.append(int(a['ID']))
        texs.append(tex + ltex)
    with open(path + '.part', 'wb') as f:
        f.write(b'BDG1' + struct.pack('<IHHI', len(ids), BADGE, BADGE, 0))
        f.write(struct.pack('<%dI' % len(ids), *ids))
        for t in texs:
            f.write(t)
    os.replace(path + '.part', path)


# ------------------------------------------------------------------------------- main

def write_index(outdir):
    """<out>/ra/index.txt, a set a line, so the menu knows each game without opening hundreds of
    files in one folder: "<ROM>\t<achievements>\t<points>\t<progression ids>\t<win condition ids>"
    (ids comma-separated, "-" for none: RetroAchievements' "Beaten" is every progression one and a
    win condition)."""
    lines = []
    for n in sorted(os.listdir(outdir)):
        if not n.endswith('.txt') or n in ('index.txt', 'unlocks.txt', 'last.txt'):
            continue
        game, prog, win = None, [], []
        with open(os.path.join(outdir, n), encoding='utf-8') as f:
            for line in f:
                p = line.rstrip('\n').split('\t')
                if p[0] == 'game' and len(p) >= 5:
                    game = p
                elif p[0] == 'ach' and len(p) >= 4:
                    if p[3] == 'progression':
                        prog.append(p[1])
                    elif p[3] == 'win_condition':
                        win.append(p[1])
        if game:
            lines.append('%s\t%s\t%s\t%s\t%s\n' % (n[:-4], game[3], game[4], ','.join(prog) or '-', ','.join(win) or '-'))
    with open(os.path.join(outdir, 'index.txt.part'), 'w', encoding='utf-8', newline='\n') as f:
        f.writelines(lines)
    os.replace(os.path.join(outdir, 'index.txt.part'), os.path.join(outdir, 'index.txt'))
    return len(lines)


def find_roms(folder):
    out = []
    for root, dirs, names in os.walk(folder):
        dirs[:] = [d for d in dirs if not d.startswith(('.', '_'))]
        for n in names:
            if os.path.splitext(n)[1].lower() in CONSOLES:
                out.append((os.path.splitext(n)[0], os.path.join(root, n)))
    return sorted(out, key=lambda r: r[0].lower())


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--roms', required=True, help='a folder of .nds and .gba ROMs (searched below too); read only')
    ap.add_argument('--out', default=os.path.join(REPO, 'out', '3ds', 'menu'))
    ap.add_argument('--cache', default=os.path.join(REPO, 'out', 'cache', 'ra'))
    ap.add_argument('--user', help='your RetroAchievements user name (the password is asked for)')
    ap.add_argument('--match', help='only ROMs whose name contains this')
    ap.add_argument('--hash-only', action='store_true', help='just say which ROMs RA has sets for')
    ap.add_argument('--force', action='store_true', help='fetch again what is cached')
    a = ap.parse_args()

    roms = find_roms(a.roms)
    if a.match:
        roms = [r for r in roms if a.match.lower() in r[0].lower()]
    print('%d ROMs; hashing (cached in %s)' % (len(roms), a.cache), flush=True)
    os.makedirs(a.cache, exist_ok=True)
    h = hashes(roms, a.cache)
    ra = RA(a.cache, a.user, a.force)
    libs, lib, sets, kind = {}, {}, {}, {}
    for stem, p in roms:
        console, _, name = console_of(p)
        kind[stem] = name
        if console not in libs:
            libs[console] = ra.hash_library(console)
            sets.update(ra.games_with_sets(console))   # RA's game ids are one numbering for all consoles
        lib[stem] = libs[console]
    matched = [(stem, lib[stem][h[stem]]) for stem, _ in roms if stem in h and h[stem] in lib[stem]]
    with_set = [(stem, gid) for stem, gid in matched if gid in sets]
    with open(os.path.join(a.cache, 'hashes.txt'), 'w', encoding='utf-8') as f:
        for stem, _ in roms:
            gid = lib[stem].get(h.get(stem, ''), 0)
            f.write('%s\t%s\t%s\t%s\n' % (h.get(stem, '-'), stem, gid or '-', sets.get(gid, '')))
    print('%d known to RA, %d with a set (list: %s)' % (len(matched), len(with_set),
          os.path.join(a.cache, 'hashes.txt')), flush=True)
    if a.hash_only:
        return
    if not with_set:
        return
    if any(not ra.cached_game(gid) for _, gid in with_set):
        if not a.user:
            sys.exit('--user is needed to fetch the sets (the password is asked for, not stored)')
        ra.login(getpass.getpass('RetroAchievements password for %s: ' % a.user))
    outdir = os.path.join(a.out, 'ra')
    os.makedirs(outdir, exist_ok=True)
    done = 0
    kept = 0
    for stem, gid in with_set:
        # Written by an earlier run from the same patch data (the .bdg is written last): keep it.
        bdg = os.path.join(outdir, stem + '.bdg')
        patch_file = os.path.join(a.cache, 'patch_%d.json' % gid)
        if (not a.force and os.path.exists(bdg) and os.path.exists(patch_file)
                and all(os.path.exists(os.path.join(outdir, stem + e)) for e in ('.txt', '.lean'))
                and os.path.getmtime(bdg) >= os.path.getmtime(patch_file)):
            kept += 1
            done += 1
            continue
        try:
            patch = ra.game(gid)
        except Exception as e:
            print('  %s: %s' % (stem, e))
            continue
        achs = official(patch.get('Achievements', []))
        if not achs:
            continue
        txt = os.path.join(outdir, stem + '.txt')
        write_set(txt, gid, patch.get('Title') or sets.get(gid, ''), achs)
        report = compile_set(txt, os.path.join(outdir, stem + '.lean'), kind[stem])
        # What the engine won't check, for the menu ("skip" lines: id, why): an achievement
        # reading memory the engine can't see (the DS ARM9's own, or past the GBA's map), one
        # past the module's room, one rcheevos can't parse.
        skips = []
        m = re.search(r'dropped:(\S*) dtcm:(\S*)', report)
        if m:
            for part in m.group(1).split(','):
                if part:
                    skips.append((part.split('(')[0], 'parse' if '(parse)' in part else 'room'))
            skips += [(i, 'arm9' if kind[stem] == 'ds' else 'range') for i in m.group(2).split(',') if i]
        if skips:
            with open(txt, 'a', encoding='utf-8', newline='\n') as f:
                for i, why in skips:
                    f.write('skip\t%s\t%s\n' % (i, why))
        write_badges(os.path.join(outdir, stem + '.bdg'), ra, achs)
        print('  %s: %s' % (stem, report), flush=True)
        done += 1
    print('%d sets in %s (%d already there from an earlier run)' % (done, outdir, kept))
    print('index.txt: %d sets' % write_index(outdir))


if __name__ == '__main__':
    main()
