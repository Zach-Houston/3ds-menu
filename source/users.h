// Profiles (SAROO's, devdocs/users.md): several people, one card. Each user has their own play
// history, favourites, achievement unlocks and DS saves. MENU_DIR/users.txt, a user a line:
// "<id>\t<admin 0|1>\t<passcode hash in hex, or ->\t<picture, or ->\t<name>" (a line without
// the picture field, from the first build of profiles, reads too). u0, the first admin, keeps the
// files in MENU_DIR itself (so a card from before profiles is u0's); every other user has
// MENU_DIR/users/<id>/. No users.txt: one admin, "Player", and no "Who's playing?".
#pragma once
#include <3ds.h>
#include <stddef.h>

#define MAX_USERS 8

typedef struct {
	char id[8];      // "u0", "u1"...
	bool admin;
	u32 code;        // the passcode's hash, 0: none
	char pic[32];    // their picture (pictures.h), "": none
	char name[32];
} User;

void users_load(void);
void users_save(void);
int users_count(void);
const User *users_get(int i);
int users_find(const char *id);        // -1: none
int users_current(void);
void users_set_current(int i);
bool users_on(void);                   // more than one user: ask who's playing
// A user's file: MENU_DIR/<file> for u0, MENU_DIR/users/<id>/<file> for the others (its
// folder made when asked for writing).
void users_path(int user, const char *file, char *out, size_t size, bool for_writing);

int users_add(const char *name);       // -1: full
void users_rename(int i, const char *name);
bool users_remove(int i);              // not u0, not the one playing
void users_set_code(int i, const char *digits); // "" removes it
bool users_check_code(int i, const char *digits);
void users_set_admin(int i, bool admin); // u0 stays an admin
void users_set_picture(int i, const char *pic);

// The system keyboard: a name, or a passcode (digits, hidden). false: cancelled.
bool users_ask_text(const char *hint, const char *initial, char *out, size_t size);
bool users_ask_code(const char *hint, char *out, size_t size);
