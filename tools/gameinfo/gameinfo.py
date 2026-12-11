#!/usr/bin/env python3
"""gameinfo: genre, year, rating and players for the 3DS menu's DS and GBA games, from the
LaunchBox Games Database (as SAROO's tools/gameinfo; devdocs/README.md "Pages, sort and filter").

    python tools/gameinfo/gameinfo.py --metadata Metadata.zip --roms "<folder>" [--roms "<folder>"] [--out out/3ds/menu]
    python tools/gameinfo/gameinfo.py ... --dry-run      # only report the matches

Metadata.zip is LaunchBox's public database dump (https://gamesdb.launchbox-app.com/Metadata.zip,
about 110 MB; the extracted Metadata.xml works too). A .nds ROM is looked for among the "Nintendo
DS" entries, a .gba one among the "Nintendo Game Boy Advance" ones, their alternate names too. A ROM matches an entry when their titles agree ignoring case, accents,
punctuation, No-Intro's tags and a leading/trailing "The"; failing that, without their subtitles
(after " - " or ":") when only one game has that shortened title. The ROMs are only read.

<out>/gameinfo.txt (UTF-8, TAB-separated, "-" for an empty field):
  # comment
  <ROM name>  <players>  <year>  <genre>  <rating>
(the ROM name: a DS ROM's file name without ".nds", a GBA ROM's with ".gba" kept)
"rating" is LaunchBox's community rating out of 5 with one decimal; "genre" up to three of its
genres, shortened (GENRE_SHORT), comma-separated. Copy it to the SD card's /3ds/menu/.
"""
import argparse
import os
import re
import sys
import unicodedata
import xml.etree.ElementTree as ET
import zipfile

PLATFORMS = {'.nds': 'Nintendo DS', '.gba': 'Nintendo Game Boy Advance'}
HEADER = '# 3DS menu game info: ROM, players, year, genre, rating. Made by tools/gameinfo from the LaunchBox Games Database.\n'
GENRE_SHORT = {
    'Construction and Management Simulation': 'Management',
    'Flight Simulator': 'Flight Sim',
    'Life Simulation': 'Life Sim',
    'Vehicle Simulation': 'Vehicle Sim',
    'Role-Playing': 'RPG',
    'Action-Adventure': 'Action-Adventure',
}
FIELDS = ('Name', 'MaxPlayers', 'ReleaseDate', 'ReleaseYear', 'Genres', 'CommunityRating', 'CommunityRatingCount')
TAG = re.compile(r'\s*[\(\[][^\)\]]*[\)\]]')


def title_key(name):
    """'Legend of Zelda, The - Spirit Tracks (USA) (En,Fr)' -> 'legendofzeldathespirittracks'"""
    t = TAG.sub('', name)
    t = unicodedata.normalize('NFKD', t).encode('ascii', 'ignore').decode().lower()
    t = re.sub(r',\s*the\b', ' the', t)
    t = re.sub(r'^the\s+', '', t)
    t = t.replace('&', 'and')
    return re.sub(r'[^a-z0-9]', '', t)


def short_key(name):
    title = TAG.sub('', name)
    return title_key(re.split(r'\s+-\s+|:\s*', title, maxsplit=1)[0])


def open_metadata(path):
    if zipfile.is_zipfile(path):
        return zipfile.ZipFile(path).open('Metadata.xml')
    return open(path, 'rb')


def read_database(path):
    """{platform: (games, by_key, by_short)} for each of PLATFORMS."""
    games, alts, depth, root = {}, [], 0, None
    wanted = set(PLATFORMS.values())
    with open_metadata(path) as f:
        for event, el in ET.iterparse(f, events=('start', 'end')):
            if event == 'start':
                if root is None:
                    root = el
                depth += 1
                continue
            depth -= 1
            if depth != 1:
                continue
            if el.tag == 'Game' and el.findtext('Platform') in wanted:
                g = {k: (el.findtext(k) or '').strip() for k in FIELDS}
                g['Platform'] = el.findtext('Platform')
                games[el.findtext('DatabaseID')] = g
            elif el.tag == 'GameAlternateName':
                alts.append((el.findtext('DatabaseID'), el.findtext('AlternateName') or ''))
            root.clear()

    def rank(dbid):
        g = games[dbid]
        votes = int(g['CommunityRatingCount']) if g['CommunityRatingCount'].isdigit() else 0
        return (g['Genres'] != '', votes)

    out = {}
    for platform in wanted:
        by_key, short_ids = {}, {}

        def add(dbid, name):
            k = title_key(name)
            if k and (k not in by_key or rank(dbid) > rank(by_key[k])):
                by_key[k] = dbid
            k = short_key(name)
            if k:
                short_ids.setdefault(k, set()).add(dbid)
        mine = {dbid: g for dbid, g in games.items() if g['Platform'] == platform}
        for dbid, g in mine.items():
            add(dbid, g['Name'])
        for dbid, name in alts:
            if dbid in mine:
                add(dbid, name)
        by_short = {k: ids.pop() for k, ids in short_ids.items() if len(ids) == 1}
        out[platform] = (mine, by_key, by_short)
    return out


def year_of(g):
    for v in (g['ReleaseDate'], g['ReleaseYear']):
        if re.match(r'\d{4}', v):
            return v[:4]
    return '-'


def rating_of(g):
    try:
        if int(g['CommunityRatingCount'] or 0) > 0:
            return '%.1f' % float(g['CommunityRating'])
    except ValueError:
        pass
    return '-'


def genre_of(g):
    """Up to three of LaunchBox's genres, shortened, comma-separated (the menu's Genre filter
    matches any of them; it shows them in this order)."""
    out = []
    for genre in g['Genres'].split(';'):
        genre = GENRE_SHORT.get(genre.strip(), genre.strip()).replace(',', ' ')
        if genre and genre not in out:
            out.append(genre)
    return ','.join(out[:3]) or '-'


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--metadata', required=True, help='LaunchBox Metadata.zip or Metadata.xml')
    ap.add_argument('--roms', required=True, action='append',
                    help='a folder of .nds and .gba ROMs (searched below too; again for another); read only')
    ap.add_argument('--out', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'out', '3ds', 'menu'))
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()

    db = read_database(a.metadata)
    for platform, (games, _, _) in sorted(db.items()):
        print('%d %s games in the database' % (len(games), platform))
    # Each ROM by its name as the menu looks it up (game_art_name()): a DS ROM's file name
    # without ".nds", a GBA one's with ".gba" (149 names are both a DS and a GBA ROM)
    roms = {}
    for folder in a.roms:
        for root, dirs, names in os.walk(folder):
            dirs[:] = [d for d in dirs if not d.startswith(('.', '_'))]
            for n in names:
                stem, ext = os.path.splitext(n)
                if ext.lower() in PLATFORMS:
                    roms[stem + '.gba' if ext.lower() == '.gba' else stem] = PLATFORMS[ext.lower()]

    lines, found = [HEADER], 0
    for name in sorted(roms, key=str.lower):
        stem = name[:-4] if name.endswith('.gba') else name
        games, by_key, by_short = db[roms[name]]
        sk = short_key(stem)
        dbid = by_key.get(title_key(stem)) or by_short.get(sk)
        g = games.get(dbid)
        if not g:
            if a.dry_run:
                print('  [--] %s' % stem)
            continue
        found += 1
        players = g['MaxPlayers'] if g['MaxPlayers'].isdigit() else '-'
        fields = [name, players, year_of(g), genre_of(g), rating_of(g)]
        lines.append('\t'.join(f.replace('\t', ' ') for f in fields) + '\n')
    print('%d of %d ROMs matched' % (found, len(roms)))
    if a.dry_run:
        return
    path = os.path.join(a.out, 'gameinfo.txt')
    os.makedirs(a.out, exist_ok=True)
    with open(path + '.part', 'w', encoding='utf-8', newline='\n') as f:
        f.writelines(lines)
    os.replace(path + '.part', path)
    print('wrote %s (%d KB)' % (os.path.normpath(path), os.path.getsize(path) // 1024))


if __name__ == '__main__':
    main()
