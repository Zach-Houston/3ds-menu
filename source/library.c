#include "library.h"
#include "users.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STATE_FILE MENU_DIR "/state.txt"
#define MAX_STATE 64

static GameList *all;
static u64 *keys;     // fnv64 of each game's key, in the list's order
static struct { char key[24]; char val[168]; } state[MAX_STATE];
static int nstate;
static bool state_dirty; // changed since state.txt was read or written: lib_save_state writes only then

static u64 fnv64(const char *s)
{
	u64 h = 0xcbf29ce484222325ULL;
	while (*s) h = (h ^ (u8)*s++) * 0x100000001b3ULL;
	return h;
}

void lib_key(const Game *g, char *out, size_t size)
{
	if (g->plat == PLAT_3DS) snprintf(out, size, "tid:%016llX", (unsigned long long)g->tid);
	else snprintf(out, size, "%s", g->stem);
}

static Game *by_hash(u64 h)
{
	for (int i = 0; i < all->count; i++)
		if (keys[i] == h) return &all->g[i];
	return NULL;
}

Game *lib_find(const char *key) { return *key ? by_hash(fnv64(key)) : NULL; }

// ---- region and language ----

static bool has_word(const char *s, const char *w)
{
	size_t n = strlen(w);
	for (const char *p = s; (p = strstr(p, w)); p++) {
		bool start = p == s || p[-1] == '(' || p[-1] == ',' || p[-1] == ' ';
		char e = p[n];
		if (start && (e == ')' || e == ',' || e == ' ' || !e)) return true;
	}
	return false;
}

static void region_of(Game *g)
{
	g->region = REG_OTHER;
	g->lang = 0;
	if (g->plat == PLAT_3DS) {
		// CTR-P-ABCE: the last letter is the release (E USA, P Europe, J Japan...)
		size_t n = strlen(g->code);
		char r = n ? g->code[n - 1] : 0;
		if (r == 'E') g->region = REG_USA;
		else if (strchr("PDFSIUVXYZ", r)) g->region = REG_EUROPE;
		else if (r == 'J') g->region = REG_JAPAN;
		if (strchr("EPUA", r)) g->lang |= 1 << LANG_ENGLISH;
		if (r == 'J') g->lang |= 1 << LANG_JAPANESE;
		return;
	}
	const char *s = strchr(g->stem, '(');
	if (!s) return;
	static const char *europe[] = {"Europe", "France", "Germany", "Spain", "Italy", "Netherlands", "Sweden",
	                               "UK", "Australia", "Scandinavia", NULL};
	if (has_word(s, "USA")) g->region = REG_USA;
	else if (has_word(s, "Japan")) g->region = REG_JAPAN;
	for (int i = 0; g->region == REG_OTHER && europe[i]; i++)
		if (has_word(s, europe[i])) g->region = REG_EUROPE;
	// Languages: the "(En,Fr,De)" list when there is one, else the region's own.
	if (has_word(s, "En")) g->lang |= 1 << LANG_ENGLISH;
	if (has_word(s, "Ja")) g->lang |= 1 << LANG_JAPANESE;
	bool listed = strstr(s, ",") && (has_word(s, "En") || has_word(s, "Fr") || has_word(s, "De") || has_word(s, "Ja"));
	if (!listed) {
		if (has_word(s, "USA") || has_word(s, "Europe") || has_word(s, "UK") || has_word(s, "Australia") ||
		    has_word(s, "World"))
			g->lang |= 1 << LANG_ENGLISH;
		if (has_word(s, "Japan")) g->lang |= 1 << LANG_JAPANESE;
	}
}

// ---- gameinfo.txt: "<ROM>\t<players>\t<year>\t<genre,genre>\t<rating>" (tools/gameinfo) ----

#define GAMEINFO_FILE MENU_DIR "/gameinfo.txt"
#define MAX_GENRES 32

static char genres[MAX_GENRES][24];
static int ngenres;

int lib_genre_count(void) { return ngenres; }
const char *lib_genre(int id) { return id >= 0 && id < ngenres ? genres[id] : ""; }

static int genre_id(const char *name)
{
	for (int i = 0; i < ngenres; i++)
		if (!strcmp(genres[i], name)) return i;
	if (ngenres == MAX_GENRES) return -1;
	snprintf(genres[ngenres], sizeof(genres[0]), "%s", name);
	return ngenres++;
}

static void gameinfo_load(void)
{
	ngenres = 0;
	FILE *f = fopen(GAMEINFO_FILE, "r");
	if (!f) return;
	static char line[400];
	while (fgets(line, sizeof(line), f)) {
		if (line[0] == '#') continue;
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
		if (n < 5) continue;
		// a GBA ROM's line is "<stem>.gba" (game_art_name: a DS and a GBA ROM may share a name)
		size_t len = strlen(field[0]);
		bool gba = len > 4 && !strcmp(field[0] + len - 4, ".gba");
		if (gba) field[0][len - 4] = 0;
		Game *g = lib_find(field[0]);
		if (!g || g->plat == PLAT_3DS || (g->plat == PLAT_GBA) != gba) continue;
		g->players = (u8)atoi(field[1]);
		g->year = (u16)atoi(field[2]);
		g->rating = strcmp(field[4], "-") ? (u8)(atof(field[4]) * 10 + 0.5) : 0;
		g->genres = 0;
		if (strcmp(field[3], "-"))
			for (char *s = strtok(field[3], ","); s; s = strtok(NULL, ",")) {
				int id = genre_id(s);
				if (id >= 0) g->genres |= 1u << id;
			}
	}
	fclose(f);
}

// ---- the saved state ----

void lib_state_load(void)
{
	nstate = 0;
	state_dirty = false;
	FILE *f = fopen(STATE_FILE, "r");
	if (!f) return;
	char line[200];
	while (nstate < MAX_STATE && fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *eq = strchr(line, '=');
		if (!eq || eq == line) continue;
		*eq = 0;
		snprintf(state[nstate].key, sizeof(state[nstate].key), "%.23s", line);
		snprintf(state[nstate].val, sizeof(state[nstate].val), "%.167s", eq + 1);
		nstate++;
	}
	fclose(f);
}

const char *lib_get_str(const char *key)
{
	for (int i = 0; i < nstate; i++)
		if (!strcmp(state[i].key, key)) return state[i].val;
	return "";
}

int lib_get(const char *key, int def)
{
	const char *v = lib_get_str(key);
	return *v ? atoi(v) : def;
}

void lib_set_str(const char *key, const char *value)
{
	int i = 0;
	while (i < nstate && strcmp(state[i].key, key)) i++;
	if (i == nstate) {
		if (nstate == MAX_STATE) return;
		nstate++;
		snprintf(state[i].key, sizeof(state[i].key), "%s", key);
		state[i].val[0] = 0;
		state_dirty = true;
	}
	char v[sizeof(state[i].val)];
	snprintf(v, sizeof(v), "%s", value);
	if (strcmp(state[i].val, v)) {
		memcpy(state[i].val, v, sizeof(v));
		state_dirty = true;
	}
}

void lib_set(const char *key, int value)
{
	char v[16];
	snprintf(v, sizeof(v), "%d", value);
	lib_set_str(key, v);
}

void lib_save_state(void)
{
	if (!state_dirty) return; // (going back to the system screen saved it every time: a write, a remove, a rename)
	FILE *f = fopen(STATE_FILE ".tmp", "w");
	if (!f) return;
	bool ok = true;
	for (int i = 0; i < nstate; i++) ok &= fprintf(f, "%s=%s\n", state[i].key, state[i].val) > 0;
	ok &= fclose(f) == 0;
	if (ok) {
		remove(STATE_FILE);
		ok = rename(STATE_FILE ".tmp", STATE_FILE) == 0;
	}
	if (ok) state_dirty = false;
}

// ---- plays and favourites ----

void lib_load(GameList *games)
{
	all = games;
	free(keys);
	keys = malloc(sizeof(u64) * (games->count ? games->count : 1));
	char key[180];
	for (int i = 0; i < games->count; i++) {
		lib_key(&games->g[i], key, sizeof(key));
		if (keys) keys[i] = fnv64(key);
		region_of(&games->g[i]);
	}
	gameinfo_load();
}

void lib_user(GameList *games)
{
	for (int i = 0; i < games->count; i++) {
		games->g[i].plays = 0;
		games->g[i].last_played = 0;
		games->g[i].fav = 0;
	}
	if (!keys) return;
	char path[160], line[240];
	users_path(users_current(), "plays.txt", path, sizeof(path), false);
	FILE *f = fopen(path, "r");
	if (f) {
		while (fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\r\n")] = 0;
			char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
			if (!t2) continue;
			*t1 = 0;
			Game *g = by_hash(fnv64(line));
			if (!g) continue;
			g->plays = (u16)strtoul(t1 + 1, NULL, 10);
			g->last_played = (u32)strtoul(t2 + 1, NULL, 10);
		}
		fclose(f);
	}
	users_path(users_current(), "favorites.txt", path, sizeof(path), false);
	f = fopen(path, "r");
	if (f) {
		while (fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\r\n")] = 0;
			Game *g = *line ? by_hash(fnv64(line)) : NULL;
			if (g) g->fav = 1;
		}
		fclose(f);
	}
}

// Rewrites one of the user's files: the lines of games on the card from the list (keys of
// games not on the card now are kept as they were).
static void rewrite(const char *file, bool plays)
{
	char path[160], tmp[168], line[240];
	users_path(users_current(), file, path, sizeof(path), true);
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE *out = fopen(tmp, "w");
	if (!out) return;
	bool ok = true;
	FILE *in = fopen(path, "r");
	if (in) { // lines for games not on the card now: kept
		while (fgets(line, sizeof(line), in)) {
			line[strcspn(line, "\r\n")] = 0;
			char k[sizeof(line)];
			memcpy(k, line, sizeof(k));
			char *t = strchr(k, '\t');
			if (t) *t = 0;
			if (*k && !by_hash(fnv64(k))) ok &= fprintf(out, "%s\n", line) > 0;
		}
		fclose(in);
	}
	char key[180];
	for (int i = 0; i < all->count; i++) {
		const Game *g = &all->g[i];
		lib_key(g, key, sizeof(key));
		if (plays && g->plays) ok &= fprintf(out, "%s\t%u\t%lu\n", key, g->plays, (unsigned long)g->last_played) > 0;
		if (!plays && g->fav) ok &= fprintf(out, "%s\n", key) > 0;
	}
	ok &= fclose(out) == 0;
	if (ok) {
		remove(path);
		rename(tmp, path);
	}
}

void lib_played(Game *g)
{
	if (g->plays < 65535) g->plays++;
	g->last_played = (u32)time(NULL);
	rewrite("plays.txt", true);
}

void lib_toggle_fav(Game *g)
{
	g->fav = !g->fav;
	rewrite("favorites.txt", false);
}
