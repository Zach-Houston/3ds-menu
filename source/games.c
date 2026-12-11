#include "games.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>

// SMDH layout (the icon/title file of a 3DS title), as in 3ds-hbmenu.
typedef struct {
	u32 magic;
	u16 version, reserved;
	struct { u16 short_desc[0x40]; u16 long_desc[0x80]; u16 publisher[0x40]; } titles[16];
	u8 ratings[0x10];
	u32 region_lock;
	u8 matchmaker[0xC];
	u32 flags;
	u16 eula_version, reserved2;
	u32 default_frame, cec_id;
	u8 reserved3[8];
	u8 small_icon[0x480];
	u16 big_icon[0x900];
} Smdh;

void game_art_name(const Game *g, char *out, size_t size)
{
	snprintf(out, size, g->plat == PLAT_GBA ? "%s.gba" : "%s", g->stem);
}

const char *plat_name(int plat)
{
	return plat == PLAT_3DS ? "3DS" : plat == PLAT_GBA ? "GBA" : "DS";
}

static u32 name_color(const char *s)
{
	u32 h = 2166136261u;
	while (*s) h = (h ^ (u8)*s++) * 16777619u;
	return h;
}

static void push(GameList *l, const Game *g)
{
	if ((l->count & 63) == 0) {
		Game *n = realloc(l->g, sizeof(Game) * (l->count + 64));
		if (!n) return;
		l->g = n;
	}
	l->g[l->count++] = *g;
}

// ---- installed 3DS titles ----

static bool read_smdh(u64 tid, FS_MediaType media, Smdh *out)
{
	static const u32 file_path[5] = {0, 0, 2, 0x6E6F6369 /* "icon" */, 0};
	u32 arch_path[4] = {(u32)tid, (u32)(tid >> 32), media, 0};
	FS_Path apath = {PATH_BINARY, sizeof(arch_path), arch_path};
	FS_Path fpath = {PATH_BINARY, sizeof(file_path), file_path};
	Handle fh;
	if (R_FAILED(FSUSER_OpenFileDirectly(&fh, ARCHIVE_SAVEDATA_AND_CONTENT, apath, fpath, FS_OPEN_READ, 0)))
		return false;
	u32 got = 0;
	Result r = FSFILE_Read(fh, &got, 0, out, sizeof(*out));
	FSFILE_Close(fh);
	return R_SUCCEEDED(r) && got == sizeof(*out) && out->magic == 0x48444D53; // "SMDH"
}

static void scan_titles(GameList *l, FS_MediaType media)
{
	u32 n = 0;
	if (R_FAILED(AM_GetTitleCount(media, &n)) || n == 0) return;
	u64 *ids = malloc(n * sizeof(u64));
	if (!ids) return;
	u32 got = 0;
	if (R_SUCCEEDED(AM_GetTitleList(&got, media, n, ids))) {
		u64 self = 0;
		APT_GetProgramID(&self);
		Smdh *smdh = malloc(sizeof(Smdh));
		for (u32 i = 0; smdh && i < got; i++) {
			u64 tid = ids[i];
			if ((tid >> 32) != 0x00040000 || tid == self) continue; // applications only
			if (!read_smdh(tid, media, smdh)) continue;
			Game g = {0};
			g.plat = PLAT_3DS;
			g.tid = tid;
			g.media = media;
			// English title, else Japanese
			const u16 *t = smdh->titles[1].short_desc[0] ? smdh->titles[1].short_desc : smdh->titles[0].short_desc;
			ssize_t len = utf16_to_utf8((u8 *)g.name, t, sizeof(g.name) - 1);
			if (len <= 0) continue;
			g.name[len] = 0;
			AM_GetTitleProductCode(media, tid, g.code);
			g.code[sizeof(g.code) - 1] = 0;
			snprintf(g.stem, sizeof(g.stem), "%s", g.code[0] ? g.code : "unknown");
			g.icon = malloc(sizeof(smdh->big_icon));
			if (g.icon) memcpy(g.icon, smdh->big_icon, sizeof(smdh->big_icon));
			g.color = name_color(g.name);
			push(l, &g);
		}
		free(smdh);
	}
	free(ids);
}

// ---- DS and GBA ROMs ----

// "Game Title (USA) (En,Fr) [b]" -> "Game Title"
static void display_name(const char *stem, char *out, size_t size)
{
	size_t o = 0;
	int depth = 0;
	for (const char *p = stem; *p && o + 1 < size; p++) {
		if (*p == '(' || *p == '[') depth++;
		else if ((*p == ')' || *p == ']') && depth) depth--;
		else if (!depth) out[o++] = *p;
	}
	while (o && out[o - 1] == ' ') o--;
	out[o] = 0;
	if (!o) snprintf(out, size, "%.*s", (int)size - 1, stem); // name cut to fit
}

static void add_rom(GameList *l, const char *path, const char *file)
{
	const char *dot = strrchr(file, '.');
	if (!dot || (strcasecmp(dot, ".nds") && strcasecmp(dot, ".gba"))) return;
	Game g = {0};
	// A path or name that doesn't fit is skipped: cut short it couldn't be launched or matched.
	if (strlen(path) >= sizeof(g.path) || (size_t)(dot - file) >= sizeof(g.stem)) return;
	g.plat = strcasecmp(dot, ".gba") ? PLAT_DS : PLAT_GBA;
	strcpy(g.path, path);
	memcpy(g.stem, file, dot - file);
	display_name(g.stem, g.name, sizeof(g.name));
	g.color = name_color(g.name);
	push(l, &g);
}

void games_read_code(Game *g)
{
	if (g->plat == PLAT_3DS || g->code_read) return;
	g->code_read = 1;
	FILE *f = fopen(g->path, "rb");
	if (!f) return;
	// game code at 0x0C in a DS cartridge's header, 0xAC in a GBA one's
	if (fseek(f, g->plat == PLAT_GBA ? 0xAC : 0x0C, SEEK_SET) == 0 && fread(g->code, 1, 4, f) == 4) g->code[4] = 0;
	else g->code[0] = 0;
	fclose(f);
}

static void scan_dir(GameList *l, const char *dir, int depth)
{
	DIR *d = opendir(dir);
	if (!d) return;
	struct dirent *e;
	char path[600];
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.' || e->d_name[0] == '_') continue;
		if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= sizeof(path)) continue;
		if (e->d_type == DT_DIR) {
			if (depth < 2) scan_dir(l, path, depth + 1);
		} else {
			add_rom(l, path, e->d_name);
		}
	}
	closedir(d);
}

static void scan_roms(GameList *l)
{
	bool any = false;
	FILE *cfg = fopen(MENU_DIR "/config.ini", "r");
	if (cfg) {
		char line[256];
		while (fgets(line, sizeof(line), cfg)) {
			line[strcspn(line, "\r\n")] = 0;
			if (strncmp(line, "rom_dir=", 8)) continue;
			char dir[256];
			snprintf(dir, sizeof(dir), "sdmc:%s", line + 8);
			scan_dir(l, dir, 0);
			any = true;
		}
		fclose(cfg);
	}
	if (!any) {
		static const char *defaults[] = {"sdmc:/roms/nds", "sdmc:/roms/ds", "sdmc:/nds", "sdmc:/roms/gba", "sdmc:/gba"};
		for (int i = 0; i < 5; i++) scan_dir(l, defaults[i], 0);
	}
}

static int by_name(const void *a, const void *b)
{
	return strcasecmp(((const Game *)a)->name, ((const Game *)b)->name);
}

void games_scan(GameList *l)
{
	l->g = NULL;
	l->count = 0;
	scan_titles(l, MEDIATYPE_SD);
	scan_titles(l, MEDIATYPE_GAME_CARD);
	scan_roms(l);
	if (l->count) qsort(l->g, l->count, sizeof(Game), by_name);
}

void games_free(GameList *l)
{
	for (int i = 0; i < l->count; i++) free(l->g[i].icon);
	free(l->g);
	l->g = NULL;
	l->count = 0;
}
