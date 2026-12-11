// Starting games.
//
// 3DS titles: an APT application jump (the system closes the menu and starts the title).
//
// DS ROMs go through TWiLight Menu++ (devdocs/twilight.md): we set its "last played ROM" and
// autorun in sd:/_nds/TWiLightMenu/settings.ini, then jump to its title, which boots the ROM
// with nds-bootstrap at once (holding B cancels). The values we changed are kept in
// MENU_DIR/twilight_restore.ini and put back when the menu next starts (launch_restore()), so
// starting TWiLight from the HOME Menu still shows its own menu.
#include "launch.h"
#include "ra.h"
#include "users.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TWL_SETTINGS "sdmc:/_nds/TWiLightMenu/settings.ini"
#define TWL_SECTION "SRLOADER"
#define TWL_TITLE_ID 0x0004800453524C41ULL // TWiLight Menu++'s CIA (DSi title 00030004-SRLA)
#define RESTORE_FILE MENU_DIR "/twilight_restore.ini"

static bool app_jump(u64 tid, FS_MediaType media)
{
	static u8 param[0x300], hmac[0x20];
	memset(param, 0, sizeof(param));
	memset(hmac, 0, sizeof(hmac));
	if (R_FAILED(APT_PrepareToDoApplicationJump(0, tid, media))) return false;
	return R_SUCCEEDED(APT_DoApplicationJump(param, sizeof(param), hmac));
}

// ---- a small INI editor (keeps every other line as it was) ----

typedef struct {
	char *text; // whole file, NUL-terminated
	size_t len;
} Ini;

static bool ini_load(Ini *ini, const char *path)
{
	ini->text = NULL;
	ini->len = 0;
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n < 0 || n > 256 * 1024) { fclose(f); return false; }
	ini->text = malloc(n + 1);
	if (!ini->text || fread(ini->text, 1, n, f) != (size_t)n) { fclose(f); free(ini->text); ini->text = NULL; return false; }
	fclose(f);
	ini->text[n] = 0;
	ini->len = n;
	return true;
}

static bool ini_save(const Ini *ini, const char *path)
{
	char tmp[256];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE *f = fopen(tmp, "wb");
	if (!f) return false;
	bool ok = fwrite(ini->text, 1, ini->len, f) == ini->len;
	ok = (fclose(f) == 0) && ok;
	if (ok) {
		remove(path);
		ok = rename(tmp, path) == 0;
	}
	return ok;
}

// Finds "key = value" in [section]. Returns the line's start and end (offsets), or false.
static bool ini_find(const Ini *ini, const char *section, const char *key, size_t *ls, size_t *le, size_t *sec_end)
{
	bool in = false;
	size_t klen = strlen(key);
	*sec_end = (size_t)-1;
	for (size_t p = 0; p < ini->len;) {
		size_t e = p;
		while (e < ini->len && ini->text[e] != '\n') e++;
		const char *s = ini->text + p;
		while (s < ini->text + e && (*s == ' ' || *s == '\t')) s++;
		if (*s == '[') {
			if (in) { *sec_end = p; return false; }
			const char *close = memchr(s, ']', ini->text + e - s);
			in = close && (size_t)(close - s - 1) == strlen(section) && !strncasecmp(s + 1, section, close - s - 1);
		} else if (in && !strncasecmp(s, key, klen)) {
			const char *q = s + klen;
			while (*q == ' ' || *q == '\t') q++;
			if (*q == '=') { *ls = p; *le = e; return true; }
		}
		p = e < ini->len ? e + 1 : e;
	}
	if (in) *sec_end = ini->len;
	return false;
}

// The value of key, or false if absent.
static bool ini_get(const Ini *ini, const char *section, const char *key, char *out, size_t size)
{
	size_t ls, le, se;
	if (!ini_find(ini, section, key, &ls, &le, &se)) return false;
	const char *v = memchr(ini->text + ls, '=', le - ls) + 1;
	while (*v == ' ' || *v == '\t') v++;
	size_t n = ini->text + le - v;
	while (n && (v[n - 1] == '\r' || v[n - 1] == ' ')) n--;
	if (n >= size) n = size - 1;
	memcpy(out, v, n);
	out[n] = 0;
	return true;
}

static void ini_splice(Ini *ini, size_t at, size_t remove_len, const char *ins)
{
	size_t il = strlen(ins);
	char *t = malloc(ini->len - remove_len + il + 1);
	if (!t) return;
	memcpy(t, ini->text, at);
	memcpy(t + at, ins, il);
	memcpy(t + at + il, ini->text + at + remove_len, ini->len - at - remove_len + 1);
	free(ini->text);
	ini->text = t;
	ini->len = ini->len - remove_len + il;
}

// Sets key (value NULL removes it). Adds the key, or the section, if missing.
static void ini_set(Ini *ini, const char *section, const char *key, const char *value)
{
	size_t ls, le, se;
	bool crlf = strstr(ini->text ? ini->text : "", "\r\n") != NULL;
	const char *nl = crlf ? "\r\n" : "\n";
	char line[512];
	if (value) snprintf(line, sizeof(line), "%s = %s%s", key, value, nl);
	if (!ini->text) { ini->text = calloc(1, 1); ini->len = 0; if (!ini->text) return; }
	if (ini_find(ini, section, key, &ls, &le, &se)) {
		size_t end = le < ini->len ? le + 1 : le; // with its newline
		ini_splice(ini, ls, end - ls, value ? line : "");
	} else if (value) {
		if (se == (size_t)-1) { // no such section: add it at the end
			char head[64];
			snprintf(head, sizeof(head), "%s[%s]%s", (ini->len && ini->text[ini->len - 1] != '\n') ? nl : "", section, nl);
			ini_splice(ini, ini->len, 0, head);
			se = ini->len;
		}
		if (se > 0 && se == ini->len && ini->text[se - 1] != '\n') {
			ini_splice(ini, se, 0, nl);
			se += strlen(nl);
		}
		ini_splice(ini, se, 0, line);
	}
}

// ---- TWiLight Menu++ ----

static const char *twl_keys[] = {"ROM_PATH", "PREVIOUS_USED_DEVICE", "LAUNCH_TYPE", "AUTORUNGAME",
                                 "HOMEBREW_BOOTSTRAP", "DSI_SPLASH", "BOOTSTRAP_FILE", "SHOWLOGO"};
#define TWL_KEY_COUNT (sizeof(twl_keys) / sizeof(twl_keys[0]))

void launch_restore(void)
{
	Ini saved, twl;
	if (!ini_load(&saved, RESTORE_FILE)) return;
	if (ini_load(&twl, TWL_SETTINGS)) {
		char v[300];
		for (size_t i = 0; i < TWL_KEY_COUNT; i++) {
			if (!ini_get(&saved, "saved", twl_keys[i], v, sizeof(v))) continue;
			// Never autorun after a restore: TWiLight from HOME must show its menu. (A card's
			// saved values once held AUTORUNGAME = 1 though the user never set it, cause unknown.)
			if (!strcmp(twl_keys[i], "AUTORUNGAME") && !strcmp(v, "1")) snprintf(v, sizeof(v), "0");
			// "-" marks a key that wasn't there before
			ini_set(&twl, TWL_SECTION, twl_keys[i], strcmp(v, "-") ? v : NULL);
		}
		if (ini_save(&twl, TWL_SETTINGS)) remove(RESTORE_FILE);
		free(twl.text);
	}
	free(saved.text);
}

// ---- each user's DS saves (users.h, devdocs/users.md) ----
//
// TWiLight keeps one save per ROM, <ROM's folder>/saves/<ROM>.sav: the live one, played by
// whoever started the game last (MENU_DIR/save_owners.txt, "<ROM>\t<user id>"; none: u0). Each
// user's others wait in their own folder: MENU_DIR/saves/ for u0, MENU_DIR/users/<id>/saves/.
// Before a start: a live save that isn't the player's goes to its owner's folder, the player's
// own comes out of theirs. Only renames on the card, never a delete; anything in the way stops
// the start with nothing moved.

#define OWNERS MENU_DIR "/save_owners.txt"

static void owner_of(const char *stem, char *out, size_t size)
{
	snprintf(out, size, "u0");
	FILE *f = fopen(OWNERS, "r");
	if (!f) return;
	char line[320];
	size_t n = strlen(stem);
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!strncmp(line, stem, n) && line[n] == '\t') snprintf(out, size, "%s", line + n + 1);
	}
	fclose(f);
}

static bool set_owner(const char *stem, const char *id)
{
	FILE *in = fopen(OWNERS, "r"), *out = fopen(OWNERS ".tmp", "w");
	if (!out) {
		if (in) fclose(in);
		return false;
	}
	bool ok = true;
	char line[320];
	size_t n = strlen(stem);
	while (in && fgets(line, sizeof(line), in)) {
		line[strcspn(line, "\r\n")] = 0;
		if (*line && !(!strncmp(line, stem, n) && line[n] == '\t')) ok &= fprintf(out, "%s\n", line) > 0;
	}
	if (in) fclose(in);
	if (strcmp(id, "u0")) ok &= fprintf(out, "%s\t%s\n", stem, id) > 0; // u0's: no line
	ok &= fclose(out) == 0;
	if (!ok) return false;
	remove(OWNERS);
	return rename(OWNERS ".tmp", OWNERS) == 0;
}

static void parked(const char *id, const char *stem, char *out, size_t size, bool make)
{
	if (!strcmp(id, "u0")) {
		if (make) mkdir(MENU_DIR "/saves", 0777);
		snprintf(out, size, MENU_DIR "/saves/%s.sav", stem);
	} else {
		if (make) {
			char dir[96];
			mkdir(MENU_DIR "/users", 0777);
			snprintf(dir, sizeof(dir), MENU_DIR "/users/%s", id);
			mkdir(dir, 0777);
			snprintf(dir, sizeof(dir), MENU_DIR "/users/%s/saves", id);
			mkdir(dir, 0777);
		}
		snprintf(out, size, MENU_DIR "/users/%s/saves/%s.sav", id, stem);
	}
}

static bool exists(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0;
}

static bool user_saves(const Game *g, char *err, size_t err_size)
{
	const User *me = users_get(users_current());
	if (!me) return true;
	char live[480], dir[300];
	const char *slash = strrchr(g->path, '/');
	snprintf(dir, sizeof(dir), "%.*s/saves", (int)(slash - g->path), g->path);
	snprintf(live, sizeof(live), "%s/%s.sav", dir, g->stem);
	char owner[8], mine[320], theirs[320];
	owner_of(g->stem, owner, sizeof(owner));
	if (!strcmp(owner, me->id) && exists(live)) return true; // the player's own, in place
	if (exists(live) && strcmp(owner, me->id)) {
		parked(owner, g->stem, theirs, sizeof(theirs), true);
		if (exists(theirs) || rename(live, theirs)) {
			snprintf(err, err_size, "Couldn't put away the last player's save (nothing was moved)");
			return false;
		}
	}
	parked(me->id, g->stem, mine, sizeof(mine), false);
	if (exists(mine)) {
		mkdir(dir, 0777);
		if (rename(mine, live)) {
			snprintf(err, err_size, "Couldn't bring out your save");
			return false;
		}
	}
	if (!set_owner(g->stem, me->id)) {
		snprintf(err, err_size, "Couldn't write " OWNERS);
		return false;
	}
	return true;
}

static bool launch_ds(const Game *g, char *err, size_t err_size)
{
	AM_TitleEntry info;
	u64 tid = TWL_TITLE_ID;
	if (R_FAILED(AM_GetTitleInfo(MEDIATYPE_NAND, 1, &tid, &info))) {
		snprintf(err, err_size, "TWiLight Menu++ isn't installed (as a CIA)");
		return false;
	}
	if (strncmp(g->path, "sdmc:/", 6)) {
		snprintf(err, err_size, "Only ROMs on the SD card can be started");
		return false;
	}
	Ini twl;
	if (!ini_load(&twl, TWL_SETTINGS)) {
		snprintf(err, err_size, "Start TWiLight Menu++ once first (no settings.ini yet)");
		return false;
	}
	if (!user_saves(g, err, err_size)) {
		free(twl.text);
		return false;
	}

	// Remember TWiLight's own values, unless an earlier launch's are still waiting to go back
	// (then only the keys that launch didn't change yet are added: a key this build changes that
	// an older one didn't, so it goes back too).
	{
		Ini saved = {0};
		bool had = ini_load(&saved, RESTORE_FILE), changed = !had;
		char v[300], old[300];
		for (size_t i = 0; i < TWL_KEY_COUNT; i++) {
			if (had && ini_get(&saved, "saved", twl_keys[i], old, sizeof(old))) continue;
			ini_set(&saved, "saved", twl_keys[i], ini_get(&twl, TWL_SECTION, twl_keys[i], v, sizeof(v)) ? v : "-");
			changed = true;
		}
		bool ok = !changed || ini_save(&saved, RESTORE_FILE);
		free(saved.text);
		if (!ok) {
			free(twl.text);
			snprintf(err, err_size, "Couldn't write " RESTORE_FILE);
			return false;
		}
	}

	char rom[300];
	snprintf(rom, sizeof(rom), "sd:%s", g->path + 5); // "sdmc:/x" -> "sd:/x"
	ini_set(&twl, TWL_SECTION, "ROM_PATH", rom);
	ini_set(&twl, TWL_SECTION, "PREVIOUS_USED_DEVICE", "0"); // SD card
	ini_set(&twl, TWL_SECTION, "LAUNCH_TYPE", "1");          // a ROM through nds-bootstrap
	ini_set(&twl, TWL_SECTION, "AUTORUNGAME", "1");
	ini_set(&twl, TWL_SECTION, "HOMEBREW_BOOTSTRAP", "0");   // retail games
	ini_set(&twl, TWL_SECTION, "DSI_SPLASH", "0");
	ini_set(&twl, TWL_SECTION, "SHOWLOGO", "0");             // TWiLight's own boot logo: one screen less
	// Achievements (ra.h): sd:/NDSRA.BIN for this game, and our nds-bootstrap fork, installed as
	// the nightly one (1), for this start only (put back with the rest).
	if (ra_prepare(g)) ini_set(&twl, TWL_SECTION, "BOOTSTRAP_FILE", "1");
	bool ok = ini_save(&twl, TWL_SETTINGS);
	free(twl.text);
	if (!ok) {
		snprintf(err, err_size, "Couldn't write TWiLight's settings.ini");
		return false;
	}
	if (!app_jump(TWL_TITLE_ID, MEDIATYPE_NAND)) {
		launch_restore();
		snprintf(err, err_size, "The system refused to start TWiLight Menu++");
		return false;
	}
	return true;
}

bool launch_game(const Game *g, char *err, size_t err_size)
{
	if (g->plat == PLAT_DS) return launch_ds(g, err, err_size);
	if (g->plat == PLAT_GBA) { // played inside the menu (gba.h), never jumped to
		snprintf(err, err_size, "GBA games are played inside the menu");
		return false;
	}
	if (!app_jump(g->tid, g->media)) {
		snprintf(err, err_size, "The system refused to start this title");
		return false;
	}
	return true;
}
