// User pictures (devdocs/users.md): MENU_DIR/users/pictures/<name>.tex, each a 64x64 RGB565
// texture in boxtool's .tex format, made by tools/avatartool from any PNG or JPG (cropped to the
// middle square). Read when first drawn and kept.
#pragma once
#include <3ds.h>

#define PICTURES_DIR "sdmc:/3ds/menu/users/pictures"

void pic_scan(void);                  // the folder's pictures, for the picker (sorted by name)
int pic_count(void);
const char *pic_name(int i);          // without ".tex"
void pic_draw(const char *name, float x, float y, float size); // false: not there (nothing drawn)
// The user's picture, or a disc in a colour from their name with their initial.
void pic_draw_user(int user, float x, float y, float size);
void pic_free(void);                  // at exit
