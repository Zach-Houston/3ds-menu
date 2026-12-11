#include "users.h"
#include "games.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define USERS_FILE MENU_DIR "/users.txt"

static User users[MAX_USERS];
static int nusers, current;

static u32 code_hash(const char *s)
{
	u32 h = 2166136261u;
	while (*s) h = (h ^ (u8)*s++) * 16777619u;
	return h ? h : 1;
}

void users_load(void)
{
	nusers = 0;
	current = 0;
	FILE *f = fopen(USERS_FILE, "r");
	if (f) {
		char line[160];
		while (nusers < MAX_USERS && fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\r\n")] = 0;
			char id[8], admin[4], code[16], pic[40] = "-", name[64];
			int tabs = 0;
			for (char *p = line; *p; p++) tabs += *p == '\t';
			if (tabs >= 4) {
				if (sscanf(line, "%7[^\t]\t%3[^\t]\t%15[^\t]\t%39[^\t]\t%63[^\n]", id, admin, code, pic, name) != 5) continue;
			} else if (sscanf(line, "%7[^\t]\t%3[^\t]\t%15[^\t]\t%63[^\n]", id, admin, code, name) != 4) {
				continue;
			}
			User *u = &users[nusers++];
			memset(u, 0, sizeof(*u));
			snprintf(u->id, sizeof(u->id), "%s", id);
			u->admin = admin[0] == '1';
			u->code = strcmp(code, "-") ? (u32)strtoul(code, NULL, 16) : 0;
			if (strcmp(pic, "-")) snprintf(u->pic, sizeof(u->pic), "%.31s", pic);
			snprintf(u->name, sizeof(u->name), "%.31s", name);
		}
		fclose(f);
	}
	if (!nusers || strcmp(users[0].id, "u0")) { // the first admin keeps MENU_DIR's own files
		memmove(users + 1, users, sizeof(User) * (nusers < MAX_USERS ? nusers : MAX_USERS - 1));
		if (nusers < MAX_USERS) nusers++;
		memset(&users[0], 0, sizeof(User));
		snprintf(users[0].id, sizeof(users[0].id), "u0");
		snprintf(users[0].name, sizeof(users[0].name), "Player");
	}
	users[0].admin = true;
}

void users_save(void)
{
	FILE *f = fopen(USERS_FILE ".tmp", "w");
	if (!f) return;
	bool ok = true;
	for (int i = 0; i < nusers; i++) {
		const User *u = &users[i];
		char code[12] = "-";
		if (u->code) snprintf(code, sizeof(code), "%08lx", (unsigned long)u->code);
		ok &= fprintf(f, "%s\t%d\t%s\t%s\t%s\n", u->id, u->admin, code, u->pic[0] ? u->pic : "-", u->name) > 0;
	}
	ok &= fclose(f) == 0;
	if (ok) {
		remove(USERS_FILE);
		rename(USERS_FILE ".tmp", USERS_FILE);
	}
}

int users_count(void) { return nusers; }
const User *users_get(int i) { return i >= 0 && i < nusers ? &users[i] : NULL; }
int users_current(void) { return current; }
void users_set_current(int i) { if (i >= 0 && i < nusers) current = i; }
bool users_on(void) { return nusers > 1; }

int users_find(const char *id)
{
	for (int i = 0; i < nusers; i++)
		if (!strcmp(users[i].id, id)) return i;
	return -1;
}

void users_path(int user, const char *file, char *out, size_t size, bool for_writing)
{
	const User *u = users_get(user);
	if (!u || !strcmp(u->id, "u0")) {
		snprintf(out, size, MENU_DIR "/%s", file);
		return;
	}
	if (for_writing) {
		mkdir(MENU_DIR "/users", 0777);
		char dir[64];
		snprintf(dir, sizeof(dir), MENU_DIR "/users/%s", u->id);
		mkdir(dir, 0777);
		// a path with a folder in it ("saves/x.sav"): that folder too
		const char *slash = strrchr(file, '/');
		if (slash) {
			char sub[160];
			snprintf(sub, sizeof(sub), "%s/%.*s", dir, (int)(slash - file), file);
			mkdir(sub, 0777);
		}
	}
	snprintf(out, size, MENU_DIR "/users/%s/%s", u->id, file);
}

int users_add(const char *name)
{
	if (nusers >= MAX_USERS) return -1;
	// the lowest free id (a removed user's folder stays, so an id isn't reused while it exists)
	char id[8];
	for (int n = 1; n < 100; n++) {
		snprintf(id, sizeof(id), "u%d", n);
		char dir[64];
		snprintf(dir, sizeof(dir), MENU_DIR "/users/%s", id);
		struct stat st;
		if (users_find(id) < 0 && stat(dir, &st) != 0) break;
	}
	User *u = &users[nusers];
	memset(u, 0, sizeof(*u));
	snprintf(u->id, sizeof(u->id), "%s", id);
	snprintf(u->name, sizeof(u->name), "%s", name);
	return nusers++;
}

void users_rename(int i, const char *name)
{
	if (i >= 0 && i < nusers && *name) snprintf(users[i].name, sizeof(users[i].name), "%s", name);
}

bool users_remove(int i)
{
	if (i <= 0 || i >= nusers || i == current) return false;
	memmove(users + i, users + i + 1, sizeof(User) * (nusers - i - 1));
	nusers--;
	if (current > i) current--;
	return true;
}

void users_set_code(int i, const char *digits)
{
	if (i >= 0 && i < nusers) users[i].code = *digits ? code_hash(digits) : 0;
}

bool users_check_code(int i, const char *digits)
{
	return i >= 0 && i < nusers && (!users[i].code || users[i].code == code_hash(digits));
}

void users_set_admin(int i, bool admin)
{
	if (i > 0 && i < nusers) users[i].admin = admin;
}

void users_set_picture(int i, const char *pic)
{
	if (i >= 0 && i < nusers) snprintf(users[i].pic, sizeof(users[i].pic), "%s", pic);
}

static bool ask(SwkbdType type, const char *hint, const char *initial, char *out, size_t size, bool hidden)
{
	SwkbdState kb;
	swkbdInit(&kb, type, 2, (int)size - 1);
	swkbdSetHintText(&kb, hint);
	if (initial) swkbdSetInitialText(&kb, initial);
	if (hidden) swkbdSetPasswordMode(&kb, SWKBD_PASSWORD_HIDE_DELAY);
	swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
	SwkbdButton b = swkbdInputText(&kb, out, size);
	return b == SWKBD_BUTTON_CONFIRM && *out;
}

bool users_ask_text(const char *hint, const char *initial, char *out, size_t size)
{
	return ask(SWKBD_TYPE_NORMAL, hint, initial, out, size, false);
}

bool users_ask_code(const char *hint, char *out, size_t size)
{
	return ask(SWKBD_TYPE_NUMPAD, hint, NULL, out, size, true);
}
