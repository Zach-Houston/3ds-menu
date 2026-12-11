#include "ra.h"
#include "library.h"
#include "ractl.h"
#include "users.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/stat.h>

#define RA_DIR      MENU_DIR "/ra"
#define UNLOCKS     "ra/unlocks.txt"     // each user's (users_path): u0's is MENU_DIR/ra/unlocks.txt
#define INDEX       RA_DIR "/index.txt"  // tools/ratool: "<ROM>\t<achievements>\t<points>"
#define LAST        RA_DIR "/last.txt"
#define NDSRA       "sdmc:/NDSRA.BIN"
#define FORK        "sdmc:/_nds/nds-bootstrap-nightly.nds"
#define LIMIT_LINES 60                  // a frame of checking longer than ~3.8 ms (3 in a row): off
#define MAX_ACH     400
#define BADGE       32

extern const u8 ndsra_mod[];            // ra/dsmod's build (source/ndsra_mod.s)
extern const u32 ndsra_mod_size;

static u64 fnv64(const char *s)
{
	u64 h = 0xcbf29ce484222325ULL;
	while (*s) h = (h ^ (u8)*s++) * 0x100000001b3ULL;
	return h;
}

// ---- the unlock log ----

// A line of a user's unlocks.txt: "<ROM>\t<id>\t<Unix time>\t<points>" (the points since
// 2026-11-30; an older line without them: looked up in the set when needed, NO_POINTS until then).
#define NO_POINTS 0xffff
typedef struct { u64 rom; u32 id, when; u16 pts; } Unlock;
static Unlock *log_;
static int nlog, caplog;
static char news[160];

static void add_to(Unlock **arr, int *n, int *cap, u64 rom, u32 id, u32 when, u16 pts)
{
	if (*n == *cap) {
		Unlock *m = realloc(*arr, sizeof(Unlock) * (*cap = *cap ? *cap * 2 : 256));
		if (!m) return;
		*arr = m;
	}
	(*arr)[(*n)++] = (Unlock){rom, id, when, pts};
}

static u32 unlock_changes; // new unlocks this run (ra_unlock_changes: the system screen's figures)

static void log_add(u64 rom, u32 id, u32 when, u16 pts)
{
	add_to(&log_, &nlog, &caplog, rom, id, when, pts);
	unlock_changes++;
}

u32 ra_unlock_changes(void)
{
	return unlock_changes;
}

// A user's unlocks.txt into *arr (appended). romname: each line's ROM name, for the lines'
// points looked up later (NULL: not wanted).
static void read_unlocks(int user, Unlock **arr, int *n, int *cap)
{
	char path[160];
	users_path(user, UNLOCKS, path, sizeof(path), false);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	char line[512];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *t1 = strchr(line, '\t');
		if (!t1) continue;
		*t1 = 0;
		char *t2 = strchr(t1 + 1, '\t'), *t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
		u32 id = strtoul(t1 + 1, NULL, 10), when = t2 ? strtoul(t2 + 1, NULL, 10) : 0;
		u16 pts = t3 ? (u16)strtoul(t3 + 1, NULL, 10) : NO_POINTS;
		if (id) add_to(arr, n, cap, fnv64(line), id, when, pts);
	}
	fclose(f);
}

// The points of the achievements ids[0..n) of a ROM's set (its .txt), into pts (unknown ids: 0).
static void set_points(const char *stem, const u32 *ids, u16 *pts, int n)
{
	for (int i = 0; i < n; i++) pts[i] = 0;
	char path[320];
	snprintf(path, sizeof(path), MENU_DIR "/ra/%s.txt", stem);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	static char line[2048];
	while (fgets(line, sizeof(line), f)) {
		if (strncmp(line, "ach\t", 4)) continue;
		char *s = line + 4, *t = strchr(s, '\t');
		if (!t) continue;
		u32 id = strtoul(s, NULL, 10);
		u16 p = (u16)strtoul(t + 1, NULL, 10);
		for (int i = 0; i < n; i++)
			if (ids[i] == id) pts[i] = p;
	}
	fclose(f);
}

static u32 log_find(u64 rom, u32 id)
{
	for (int i = 0; i < nlog; i++)
		if (log_[i].rom == rom && log_[i].id == id) return log_[i].when ? log_[i].when : 1;
	return 0;
}

static int log_user;   // whose unlocks the log holds

static void log_load(int user)
{
	nlog = 0;
	log_user = user;
	read_unlocks(user, &log_, &nlog, &caplog);
}

// The name for the status line: the ROM's name up to its first tag.
static void short_name(char *out, size_t n, const char *rom)
{
	size_t len = strlen(rom);
	if (len >= n) len = n - 1;
	memcpy(out, rom, len);
	out[len] = 0;
	char *p = strstr(out, " (");
	if (p) *p = 0;
}

// Why nds-bootstrap didn't start the achievements (RaOut.err, RA_REFUSED_* bits), in words.
static void refused_text(u32 why, char *out, size_t size)
{
	static const struct { u32 bit; const char *text; } reasons[] = {
		{RA_REFUSED_DSI_MODE, "the game runs in DSi mode"},
		{RA_REFUSED_CARD_ENGINE, "it needs another nds-bootstrap card engine"},
		{RA_REFUSED_WRAM, "the DSi's extra memory isn't free"},
		{RA_REFUSED_LUT, "the colour filter (LUT) is on"},
		{RA_REFUSED_FLASHCARD, "it's on a flashcard"},
		{RA_REFUSED_WRAM_TEST, "the extra memory didn't work"},
		{RA_REFUSED_MODULE, "nds-bootstrap is a different version"},
	};
	out[0] = 0;
	for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++)
		if (why & reasons[i].bit)
			snprintf(out + strlen(out), size - strlen(out), "%s%s", out[0] ? ", " : "", reasons[i].text);
	if (!out[0]) snprintf(out, size, "reason %lu", (unsigned long)why);
}

// The last session's NDSRA.BIN: its unlocks into the log, how it went into last.txt.
static void collect(void)
{
	FILE *f = fopen(NDSRA, "rb");
	if (!f) return;
	RaFileHdr h;
	RaOut o;
	bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == RA_FILE_MAGIC && h.version == RA_VERSION
	          && fseek(f, h.out_off, SEEK_SET) == 0 && fread(&o, sizeof(o), 1, f) == 1;
	fclose(f);
	if (ok) {
		h.rom[sizeof(h.rom) - 1] = 0;
		char game[96];
		short_name(game, sizeof(game), h.rom);
		u64 rom = fnv64(h.rom);
		int fresh = 0;
		if (o.magic == RA_OUT_MAGIC && o.version == RA_VERSION) {
			char path[160];
			users_path(log_user, UNLOCKS, path, sizeof(path), true);
			FILE *u = fopen(path, "ab");
			u32 kept = o.nunlocks < 56 ? o.nunlocks : 56;
			u32 ids[56] = {0};
			u16 pts[56] = {0};
			for (u32 i = 0; i < kept; i++) ids[i] = o.unlock[i].id;
			set_points(h.rom, ids, pts, kept); // each unlock keeps its points (the profile's totals)
			for (u32 i = 0; i < kept; i++) {
				if (log_find(rom, o.unlock[i].id)) continue;
				u32 when = h.launch_time + o.unlock[i].frame / 60;
				log_add(rom, o.unlock[i].id, when, pts[i]);
				if (u) fprintf(u, "%s\t%lu\t%lu\t%u\n", h.rom, (unsigned long)o.unlock[i].id, (unsigned long)when, pts[i]);
				fresh++;
			}
			if (u) fclose(u);
			if (fresh)
				snprintf(news, sizeof(news), "%d achievement%s unlocked in %s", fresh, fresh == 1 ? "" : "s", game);
			else if (o.state == RA_ST_TOO_SLOW)
				snprintf(news, sizeof(news), "Achievements were too slow for %s and stopped", game);
			else if (o.state == RA_ST_LOAD_FAILED)
				snprintf(news, sizeof(news), "Achievements couldn't load for %s (%ld)", game, (long)(int32_t)o.err);
			else if (o.state == RA_ST_LOADING && o.entered)  // the diagnostic build: stuck in its first check
				snprintf(news, sizeof(news), "Achievements froze %.32s (first check)", game);
			else if (o.state == RA_ST_LOADING && o.vblanks)
				snprintf(news, sizeof(news), "Achievements were still waiting to start in %.40s (%lu s)", game, (unsigned long)(o.vblanks / 60));
			else if (o.state == RA_ST_LOADING)
				snprintf(news, sizeof(news), "Achievements loaded in %.40s, then vanished as it started", game);
			else if (o.state == RA_ST_REFUSED) {
				char why[100];
				refused_text(o.err, why, sizeof(why));
				snprintf(news, sizeof(news), "Achievements were off in %.40s: %.90s", game, why);
			}
		} else {
			// nothing written back: nds-bootstrap never looked at the file
			snprintf(news, sizeof(news), "Achievements didn't run in %.40s (the release nds-bootstrap started?)", game);
		}
		// For hardware tests: how the module did.
		FILE *l = fopen(LAST, "wb");
		if (l) {
			fprintf(l, "rom\t%s\n", h.rom);
			if (o.magic == RA_OUT_MAGIC && o.state == RA_ST_REFUSED) {
				char why[160];
				refused_text(o.err, why, sizeof(why));
				fprintf(l, "state\trefused by nds-bootstrap: %s (err %lu)\n", why, (unsigned long)o.err);
			} else if (o.magic == RA_OUT_MAGIC) {
				fprintf(l, "state\t%lu\nerr\t%ld\nframes\t%lu\nactive\t%lu\nunlocks\t%lu\nwrites\t%lu\n",
				        (unsigned long)o.state, (long)(int32_t)o.err, (unsigned long)o.frames,
				        (unsigned long)o.active, (unsigned long)o.nunlocks, (unsigned long)o.writes);
				fprintf(l, "vblanks\t%lu\nentered\t%lu\n", (unsigned long)o.vblanks, (unsigned long)o.entered);
				fprintf(l, "lines_max\t%lu\nlines_last\t%lu\nlines_avg\t%.2f\nheap\t%lu of %lu\n",
				        (unsigned long)o.max_lines, (unsigned long)o.last_lines,
				        o.sum_frames ? (double)o.sum_lines / o.sum_frames : 0.0,
				        (unsigned long)o.heap_used, (unsigned long)o.heap_size);
			} else {
				fprintf(l, "state\tnever ran (the fork wasn't used, or it didn't accept the file)\n");
			}
			fclose(l);
		}
	}
	remove(NDSRA);
}

void ra_start(int launcher)
{
	mkdir(RA_DIR, 0777);
	log_load(launcher); // the unlocks go to whoever started the game, whoever plays next
	collect();
}

void ra_set_user(int user)
{
	if (user != log_user) log_load(user);
}

// ---- index.txt in memory: each set's size, points, progression and win-condition ids ----

typedef struct {
	u64 rom;
	u16 count, points, nprog, nwin;
	u32 ids;      // its progression ids, then its win-condition ids, in id_pool
	u32 stem;     // its ROM name in stem_pool
} SetInfo;
static SetInfo *sets;
static int nsets;
static u32 *id_pool;
static char *stem_pool;
static bool index_read;

static int cmp_set(const void *a, const void *b)
{
	u64 x = ((const SetInfo *)a)->rom, y = ((const SetInfo *)b)->rom;
	return x < y ? -1 : x > y;
}

static void index_load(void)
{
	if (index_read) return;
	index_read = true;
	FILE *f = fopen(INDEX, "r");
	if (!f) return;
	int cap = 0, idcap = 0, nid = 0, stcap = 0, nst = 0;
	static char line[16384];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *field[5], *p = line;
		int n = 0;
		while (n < 5) {
			field[n++] = p;
			char *t = strchr(p, '\t');
			if (!t) break;
			*t = 0;
			p = t + 1;
		}
		if (n < 3) continue;
		if (nsets == cap) {
			SetInfo *m = realloc(sets, sizeof(SetInfo) * (cap = cap ? cap * 2 : 512));
			if (!m) break;
			sets = m;
		}
		SetInfo *s = &sets[nsets];
		memset(s, 0, sizeof(*s));
		s->rom = fnv64(field[0]);
		s->count = (u16)strtoul(field[1], NULL, 10);
		s->points = (u16)strtoul(field[2], NULL, 10);
		size_t sl = strlen(field[0]) + 1;
		if (nst + (int)sl > stcap) {
			char *m = realloc(stem_pool, stcap = (stcap + (int)sl) * 2 + 4096);
			if (!m) break;
			stem_pool = m;
		}
		memcpy(stem_pool + nst, field[0], sl);
		s->stem = nst;
		nst += sl;
		s->ids = nid;
		for (int k = 3; k < 5 && k < n; k++) {
			if (!strcmp(field[k], "-")) continue;
			for (char *q = field[k]; *q;) {
				if (nid == idcap) {
					u32 *m = realloc(id_pool, sizeof(u32) * (idcap = idcap ? idcap * 2 : 4096));
					if (!m) goto out;
					id_pool = m;
				}
				id_pool[nid++] = strtoul(q, &q, 10);
				if (k == 3) s->nprog++;
				else s->nwin++;
				while (*q == ',') q++;
				if (*q && (*q < '0' || *q > '9')) break;
			}
		}
		nsets++;
	}
out:
	fclose(f);
	qsort(sets, nsets, sizeof(SetInfo), cmp_set);
}

static SetInfo *set_find(u64 rom)
{
	SetInfo key = {.rom = rom};
	return nsets ? bsearch(&key, sets, nsets, sizeof(SetInfo), cmp_set) : NULL;
}

// One game's state from the unlocks of it u[0..n) (filling in points older lines lack).
typedef struct { int got, pts; bool beaten, mastered; u32 first, last; } GameState;

static GameState game_state(SetInfo *s, Unlock *u, int n)
{
	GameState g = {0};
	int unknown = 0;
	for (int i = 0; i < n; i++) unknown += u[i].pts == NO_POINTS;
	if (unknown && s) { // an unlock from before points were kept: its set says
		u32 *ids = malloc(sizeof(u32) * n);
		u16 *pts = malloc(sizeof(u16) * n);
		if (ids && pts) {
			for (int i = 0; i < n; i++) ids[i] = u[i].id;
			set_points(stem_pool + s->stem, ids, pts, n);
			for (int i = 0; i < n; i++)
				if (u[i].pts == NO_POINTS) u[i].pts = pts[i];
		}
		free(ids);
		free(pts);
	}
	for (int i = 0; i < n; i++) {
		g.got++;
		g.pts += u[i].pts == NO_POINTS ? 0 : u[i].pts;
		if (u[i].when && (!g.first || u[i].when < g.first)) g.first = u[i].when;
		if (u[i].when > g.last) g.last = u[i].when;
	}
	if (!s) return g;
	if (s->count && g.got > s->count) g.got = s->count;
	g.mastered = s->count && g.got >= s->count;
	// RetroAchievements' "Beaten": every progression achievement, and a win condition if it has any
	if (s->nprog + s->nwin) {
		bool all_prog = true, any_win = s->nwin == 0;
		for (int k = 0; k < s->nprog + s->nwin; k++) {
			u32 id = id_pool[s->ids + k];
			bool have = false;
			for (int i = 0; i < n && !have; i++) have = u[i].id == id;
			if (k < s->nprog) all_prog &= have;
			else any_win |= have;
		}
		g.beaten = all_prog && any_win;
	}
	return g;
}

void ra_index(GameList *games)
{
	index_load();
	for (int i = 0; i < games->count; i++) {
		Game *g = &games->g[i];
		g->ach_total = g->ach_got = g->pts_total = g->pts_got = 0;
		g->beaten = g->mastered = 0;
		g->done_at = 0;
		if (g->plat == PLAT_3DS || !g->ra) continue;
		SetInfo *s = set_find(fnv64(g->stem));
		if (s) {
			g->ach_total = s->count;
			g->pts_total = s->points;
		}
		// the user's unlocks of it (the log holds no duplicates: collect() checks), side by side
		u64 key = fnv64(g->stem);
		int n = 0;
		for (int k = 0; k < nlog; k++) n += log_[k].rom == key;
		if (!n) continue;
		Unlock *u = malloc(sizeof(Unlock) * n);
		if (!u) continue;
		int j = 0;
		for (int k = 0; k < nlog; k++)
			if (log_[k].rom == key) u[j++] = log_[k];
		GameState st = game_state(s, u, n);
		for (int k = 0, m = 0; k < nlog; k++) // the points looked up, kept for next time
			if (log_[k].rom == key) log_[k].pts = u[m++].pts;
		free(u);
		g->ach_got = (u16)st.got;
		g->pts_got = (u16)st.pts;
		g->beaten = st.beaten;
		g->mastered = st.mastered;
		g->first_at = st.first;
		g->done_at = st.last;
	}
}

static int cmp_unlock(const void *a, const void *b)
{
	u64 x = ((const Unlock *)a)->rom, y = ((const Unlock *)b)->rom;
	return x < y ? -1 : x > y;
}

void ra_user_totals(int user, RaTotals *t)
{
	memset(t, 0, sizeof(*t));
	index_load();
	Unlock *u = NULL;
	int n = 0, cap = 0;
	read_unlocks(user, &u, &n, &cap);
	if (!n) {
		free(u);
		return;
	}
	qsort(u, n, sizeof(Unlock), cmp_unlock);
	for (int i = 0; i < n;) {
		int j = i;
		while (j < n && u[j].rom == u[i].rom) j++;
		GameState st = game_state(set_find(u[i].rom), u + i, j - i);
		t->unlocks += st.got;
		t->points += st.pts;
		t->games++;
		t->mastered += st.mastered;
		t->beaten += st.beaten;
		i = j;
	}
	free(u);
}

const char *ra_news(void)
{
	return news[0] ? news : NULL;
}

// ---- before a launch ----

bool ra_fork_installed(void)
{
	// The banner's English title (UTF-16 at the banner + 0x340): "nds-bootstrap + achievements".
	FILE *f = fopen(FORK, "rb");
	if (!f) return false;
	u32 banner = 0;
	u16 t[64];
	bool ok = fseek(f, 0x68, SEEK_SET) == 0 && fread(&banner, 4, 1, f) == 1 && banner
	          && fseek(f, banner + 0x340, SEEK_SET) == 0 && fread(t, sizeof(t), 1, f) == 1;
	fclose(f);
	if (!ok) return false;
	char s[65];
	for (int i = 0; i < 64; i++) s[i] = t[i] < 128 ? (char)t[i] : '?';
	s[64] = 0;
	return strstr(s, "achievements") != NULL;
}

static void *read_all(const char *path, u32 *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *p = n > 0 && n < 4 * 1024 * 1024 ? malloc(n) : NULL;
	if (p && fread(p, 1, n, f) != (size_t)n) { free(p); p = NULL; }
	fclose(f);
	*size = p ? (u32)n : 0;
	return p;
}

static void field(char **s, char *out, size_t n); // a set line's next tab-separated field (below)

// UTF-8 to the in-game menu's 8x8 font (plain ASCII): accented letters lose their accents,
// curly quotes and dashes become plain ones, anything else a '?'. 0-ended, cut to fit.
static void to_ascii(char *out, size_t size, const char *s)
{
	// U+00C0..U+00FF without their accents
	static const char latin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
	size_t o = 0;
	while (*s && o + 1 < size) {
		u8 c = (u8)*s;
		u32 cp;
		int len;
		if (c < 0x80) { cp = c; len = 1; }
		else if ((c & 0xE0) == 0xC0 && s[1]) { cp = (c & 0x1F) << 6 | (s[1] & 0x3F); len = 2; }
		else if ((c & 0xF0) == 0xE0 && s[1] && s[2]) { cp = (c & 0x0F) << 12 | (s[1] & 0x3F) << 6 | (s[2] & 0x3F); len = 3; }
		else { cp = '?'; len = 1; while (s[len] && ((u8)s[len] & 0xC0) == 0x80) len++; }
		s += len;
		const char *rep = NULL;
		char one[2] = {0, 0};
		if (cp >= 0x20 && cp < 0x7F) one[0] = (char)cp;
		else if (cp >= 0xC0 && cp <= 0xFF) one[0] = latin1[cp - 0xC0];
		else if (cp == 0x2018 || cp == 0x2019) one[0] = '\'';
		else if (cp == 0x201C || cp == 0x201D) one[0] = '"';
		else if (cp == 0x2013 || cp == 0x2014) one[0] = '-';
		else if (cp == 0x2026) rep = "...";
		else if (cp == 0xA0 || cp == '\t') one[0] = ' ';
		else one[0] = '?';
		if (!rep) rep = one;
		for (; *rep && o + 1 < size; rep++) out[o++] = *rep;
	}
	out[o] = 0;
}

// The in-game menu's list (ractl.h RaTitle): the set's achievements in its order, the user's
// unlocks of them marked. NULL with *n 0 when there's no set file.
static RaTitle *make_titles(const Game *g, u64 key, u32 *n)
{
	*n = 0;
	char path[320];
	snprintf(path, sizeof(path), RA_DIR "/%s.txt", g->stem);
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	RaTitle *t = calloc(MAX_ACH, sizeof(RaTitle));
	if (!t) { fclose(f); return NULL; }
	static char line[2048];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!strncmp(line, "skip\t", 5)) { // after the ach lines: one the module doesn't check
			u32 id = strtoul(line + 5, NULL, 10);
			for (u32 i = 0; i < *n; i++)
				if (t[i].id == id) t[i].flags |= RA_TITLE_UNCHECKED;
			continue;
		}
		if (strncmp(line, "ach\t", 4) || *n >= MAX_ACH) continue;
		char *s = line + 4, num[16], title[160], desc[400];
		RaTitle *a = &t[*n];
		field(&s, num, sizeof(num));
		a->id = strtoul(num, NULL, 10);
		field(&s, num, sizeof(num));
		a->points = (u16)strtoul(num, NULL, 10);
		field(&s, NULL, 0); // type
		field(&s, NULL, 0); // badge
		field(&s, title, sizeof(title));
		field(&s, desc, sizeof(desc));
		to_ascii(a->title, sizeof(a->title), title);
		to_ascii(a->desc, sizeof(a->desc), desc);
		if (strlen(desc) > 0 && strlen(a->desc) == sizeof(a->desc) - 1) memcpy(a->desc + sizeof(a->desc) - 4, "...", 4);
		if (log_find(key, a->id)) a->flags |= RA_TITLE_UNLOCKED;
		(*n)++;
	}
	fclose(f);
	return t;
}

bool ra_prepare(const Game *g)
{
	remove(NDSRA);
	if (g->plat != PLAT_DS || !g->ra || !ra_fork_installed()) return false;
	char path[320];
	snprintf(path, sizeof(path), RA_DIR "/%s.lean", g->stem);
	u32 blob_size;
	u8 *blob = read_all(path, &blob_size);
	if (!blob) return false;
	u8 rom[512];
	FILE *r = fopen(g->path, "rb");
	bool ok = r && fread(rom, sizeof(rom), 1, r) == 1;
	if (r) fclose(r);
	if (!ok) { free(blob); return false; }

	u64 key = fnv64(g->stem);
	u32 nids = 0;
	for (int i = 0; i < nlog; i++) nids += log_[i].rom == key;
	static RaFileHdr h;
	memset(&h, 0, sizeof(h));
	h.magic = RA_FILE_MAGIC;
	h.version = RA_VERSION;
	memcpy(h.gamecode, rom + 0x0C, 4);
	memcpy(&h.header_crc, rom + 0x15E, 2);
	h.mod_off = 512;
	h.mod_size = ndsra_mod_size;
	h.blob_off = (h.mod_off + h.mod_size + 3) & ~3u;
	h.blob_size = blob_size;
	h.ids_off = h.blob_off + blob_size;
	h.nids = nids;
	u32 ntitles = 0;
	RaTitle *titles = make_titles(g, key, &ntitles); // the in-game menu's Achievements page
	h.titles_off = ntitles ? (h.ids_off + nids * 4 + 3) & ~3u : 0;
	h.ntitles = ntitles;
	u32 end = ntitles ? h.titles_off + ntitles * sizeof(RaTitle) : h.ids_off + nids * 4;
	h.out_off = (end + 511) & ~511u;
	h.limit_lines = LIMIT_LINES;
	h.launch_time = (u32)time(NULL);
	snprintf(h.rom, sizeof(h.rom), "%s", g->stem);

	FILE *f = fopen(NDSRA ".tmp", "wb");
	if (!f) { free(blob); free(titles); return false; }
	static const u8 zero[512];
	ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(ndsra_mod, 1, ndsra_mod_size, f) == ndsra_mod_size;
	ok = ok && fwrite(zero, 1, h.blob_off - (h.mod_off + h.mod_size), f) == h.blob_off - (h.mod_off + h.mod_size);
	ok = ok && fwrite(blob, 1, blob_size, f) == blob_size;
	for (int i = 0; ok && i < nlog; i++)
		if (log_[i].rom == key) ok = fwrite(&log_[i].id, 4, 1, f) == 1;
	if (ntitles) {
		u32 gap = h.titles_off - (h.ids_off + nids * 4);
		ok = ok && fwrite(zero, 1, gap, f) == gap && fwrite(titles, sizeof(RaTitle), ntitles, f) == ntitles;
	}
	u32 pad = h.out_off - end;
	ok = ok && fwrite(zero, 1, pad, f) == pad && fwrite(zero, 1, 512, f) == 512;  // the out sector, empty
	ok = fclose(f) == 0 && ok;
	free(blob);
	free(titles);
	if (!ok || rename(NDSRA ".tmp", NDSRA)) {
		remove(NDSRA ".tmp");
		return false;
	}
	return true;
}

// ---- the box view's set ----

static RaAch *ach;
static int nach, got, points, points_got;
static FILE *bdg;
static u32 nbdg, *bdg_ids;
typedef struct { C3D_Tex tex; C2D_Image img; bool made; } Badge;
static Badge *badges;          // [nach][2]: normal, locked
static u8 *want;               // [nach]: asked for this frame or before, not read yet
static const Tex3DS_SubTexture badge_sub = {BADGE, BADGE, 0.0f, 1.0f, 1.0f, 0.0f};

static void field(char **s, char *out, size_t n)
{
	char *t = strchr(*s, '\t');
	size_t len = t ? (size_t)(t - *s) : strlen(*s);
	if (out) snprintf(out, n, "%.*s", (int)len, *s);
	*s += len + (t ? 1 : 0);
}

static const Game *open_game;

bool ra_is_open(const Game *g) { return g && g == open_game && ach; }

bool ra_open(const Game *g)
{
	ra_close();
	if (g->plat == PLAT_3DS || !g->ra) return false;
	open_game = g;
	char path[320];
	snprintf(path, sizeof(path), RA_DIR "/%s.txt", g->stem);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	ach = calloc(MAX_ACH, sizeof(RaAch));
	if (!ach) { fclose(f); return false; }
	u64 key = fnv64(g->stem);
	static char line[2048];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!strncmp(line, "skip\t", 5)) {   // after the ach lines: one the module doesn't check
			char *s = line + 5, num[16], why[16];
			field(&s, num, sizeof(num));
			field(&s, why, sizeof(why));
			u32 id = strtoul(num, NULL, 10);
			for (int i = 0; i < nach; i++)
				if (ach[i].id == id) ach[i].skip = !strcmp(why, "arm9") || !strcmp(why, "range") ? 1 : !strcmp(why, "room") ? 2 : 3;
			continue;
		}
		if (strncmp(line, "ach\t", 4) || nach >= MAX_ACH) continue;
		char *s = line + 4, num[16];
		RaAch *a = &ach[nach];
		field(&s, num, sizeof(num));
		a->id = strtoul(num, NULL, 10);
		field(&s, num, sizeof(num));
		a->points = (u16)strtoul(num, NULL, 10);
		char type[24];
		field(&s, type, sizeof(type));
		a->type = !strcmp(type, "progression") ? RA_PROGRESSION : !strcmp(type, "win_condition") ? RA_WIN
		        : !strcmp(type, "missable") ? RA_MISSABLE : 0;
		field(&s, NULL, 0);    // badge name
		field(&s, a->title, sizeof(a->title));
		field(&s, a->desc, sizeof(a->desc));
		a->when = log_find(key, a->id);
		points += a->points;
		if (a->when) { got++; points_got += a->points; }
		nach++;
	}
	fclose(f);
	snprintf(path, sizeof(path), RA_DIR "/%s.bdg", g->stem);
	bdg = fopen(path, "rb");
	u8 hdr[16];
	if (bdg && fread(hdr, 16, 1, bdg) == 1 && !memcmp(hdr, "BDG1", 4)) {
		memcpy(&nbdg, hdr + 4, 4);
		bdg_ids = nbdg && nbdg <= 4096 ? malloc(nbdg * 4) : NULL;
		if (!bdg_ids || fread(bdg_ids, 4, nbdg, bdg) != nbdg) { free(bdg_ids); bdg_ids = NULL; nbdg = 0; }
	}
	badges = calloc(nach * 2, sizeof(Badge));
	want = calloc(nach, 1);
	return nach > 0;
}

void ra_close(void)
{
	if (badges)
		for (int i = 0; i < nach * 2; i++)
			if (badges[i].made) C3D_TexDelete(&badges[i].tex);
	free(badges);
	free(want);
	free(ach);
	free(bdg_ids);
	if (bdg) fclose(bdg);
	badges = NULL;
	want = NULL;
	ach = NULL;
	bdg_ids = NULL;
	bdg = NULL;
	nach = got = points = points_got = 0;
	nbdg = 0;
	open_game = NULL;
}

int ra_count(void) { return nach; }
int ra_unlocked(void) { return got; }
int ra_points(void) { return points; }
int ra_points_got(void) { return points_got; }
const RaAch *ra_ach(int i) { return i >= 0 && i < nach ? &ach[i] : NULL; }

int ra_find(u32 id)
{
	for (int i = 0; i < nach; i++)
		if (ach[i].id == id) return i;
	return -1;
}

bool ra_has_unlock(const Game *g, u32 id)
{
	return log_find(fnv64(g->stem), id) != 0;
}

bool ra_add_unlock(const Game *g, u32 id)
{
	u64 rom = fnv64(g->stem);
	if (log_find(rom, id)) return false;
	u32 when = (u32)time(NULL);
	int k = ra_is_open(g) ? ra_find(id) : -1;
	u16 pts = 0;
	if (k >= 0) pts = ach[k].points;
	else set_points(g->stem, &id, &pts, 1);
	log_add(rom, id, when, pts);
	char path[160];
	users_path(log_user, UNLOCKS, path, sizeof(path), true);
	FILE *u = fopen(path, "ab");
	if (u) {
		fprintf(u, "%s\t%lu\t%lu\t%u\n", g->stem, (unsigned long)id, (unsigned long)when, pts);
		fclose(u);
	}
	if (k >= 0 && !ach[k].when) {
		ach[k].when = when;
		got++;
		points_got += pts;
	}
	return true;
}

const C2D_Image *ra_badge(int i, bool locked)
{
	if (i < 0 || i >= nach || !badges) return NULL;
	Badge *b = &badges[i * 2 + (locked ? 1 : 0)];
	if (b->made) return &b->img;
	want[i] = 1;
	return NULL;
}

// Up to three badges a frame (both forms), from the .bdg: the achievement's place in it by id.
void ra_frame(void)
{
	if (!badges || !bdg || !nbdg) return;
	static u8 buf[BADGE * BADGE * 2 * 2];
	int done = 0;
	for (int i = 0; i < nach && done < 3; i++) {
		if (!want[i]) continue;
		want[i] = 0;
		u32 k = 0;
		while (k < nbdg && bdg_ids[k] != ach[i].id) k++;
		if (k == nbdg) continue;
		long off = 16 + nbdg * 4 + (long)k * sizeof(buf);
		if (fseek(bdg, off, SEEK_SET) || fread(buf, sizeof(buf), 1, bdg) != 1) continue;
		for (int form = 0; form < 2; form++) {
			Badge *b = &badges[i * 2 + form];
			if (b->made || !C3D_TexInit(&b->tex, BADGE, BADGE, GPU_RGB565)) continue;
			memcpy(b->tex.data, buf + form * BADGE * BADGE * 2, BADGE * BADGE * 2);
			C3D_TexFlush(&b->tex);
			C3D_TexSetFilter(&b->tex, GPU_LINEAR, GPU_LINEAR);
			b->img.tex = &b->tex;
			b->img.subtex = &badge_sub;
			b->made = true;
		}
		done++;
	}
}
