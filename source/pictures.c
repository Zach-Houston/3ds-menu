#include "pictures.h"
#include "ui.h"
#include "users.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_PICS 64
#define PIC_SIZE 64

typedef struct {
	char name[32];
	bool tried, ok;
	C3D_Tex tex;
	C2D_Image img;
} Pic;

static Pic pics[MAX_PICS];
static int npics;          // the folder's, from pic_scan (others are added as users name them)
static int ntotal;
static const Tex3DS_SubTexture sub = {PIC_SIZE, PIC_SIZE, 0.0f, 1.0f, 1.0f, 0.0f};

static int cmp_name(const void *a, const void *b)
{
	return strcasecmp(((const Pic *)a)->name, ((const Pic *)b)->name);
}

void pic_scan(void)
{
	// keep what's loaded: only add names not yet known
	DIR *d = opendir(PICTURES_DIR);
	if (!d) return;
	struct dirent *e;
	while ((e = readdir(d)) && ntotal < MAX_PICS) {
		size_t n = strlen(e->d_name);
		if (n < 5 || n - 4 >= sizeof(pics[0].name) || strcasecmp(e->d_name + n - 4, ".tex")) continue;
		char name[32];
		memcpy(name, e->d_name, n - 4);
		name[n - 4] = 0;
		bool known = false;
		for (int i = 0; i < ntotal; i++) known |= !strcmp(pics[i].name, name);
		if (known) continue;
		memset(&pics[ntotal], 0, sizeof(Pic));
		snprintf(pics[ntotal].name, sizeof(pics[0].name), "%s", name);
		ntotal++;
	}
	closedir(d);
	// the loaded textures' addresses move with the sort: fix their images up after
	qsort(pics, ntotal, sizeof(Pic), cmp_name);
	for (int i = 0; i < ntotal; i++) pics[i].img.tex = &pics[i].tex;
	npics = ntotal;
}

int pic_count(void) { return npics; }
const char *pic_name(int i) { return i >= 0 && i < npics ? pics[i].name : ""; }

static Pic *find(const char *name)
{
	for (int i = 0; i < ntotal; i++)
		if (!strcmp(pics[i].name, name)) return &pics[i];
	if (ntotal == MAX_PICS) return NULL;
	Pic *p = &pics[ntotal++];
	memset(p, 0, sizeof(*p));
	snprintf(p->name, sizeof(p->name), "%s", name);
	return p;
}

static bool load(Pic *p)
{
	if (p->tried) return p->ok;
	p->tried = true;
	char path[160];
	snprintf(path, sizeof(path), PICTURES_DIR "/%s.tex", p->name);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	u8 hdr[16];
	bool ok = fread(hdr, 16, 1, f) == 1 && !memcmp(hdr, "MTX1", 4) && (hdr[4] | hdr[5] << 8) == PIC_SIZE &&
	          (hdr[6] | hdr[7] << 8) == PIC_SIZE && hdr[12] == 0;
	if (ok && C3D_TexInit(&p->tex, PIC_SIZE, PIC_SIZE, GPU_RGB565)) {
		ok = fread(p->tex.data, PIC_SIZE * PIC_SIZE * 2, 1, f) == 1;
		if (ok) {
			C3D_TexFlush(&p->tex);
			C3D_TexSetFilter(&p->tex, GPU_LINEAR, GPU_LINEAR);
			p->img.tex = &p->tex;
			p->img.subtex = &sub;
		} else {
			C3D_TexDelete(&p->tex);
		}
	} else {
		ok = false;
	}
	fclose(f);
	p->ok = ok;
	return ok;
}

void pic_draw(const char *name, float x, float y, float size)
{
	Pic *p = name && *name ? find(name) : NULL;
	if (!p || !load(p)) return;
	p->img.tex = &p->tex;
	C2D_DrawImageAt(p->img, x, y, 0.5f, NULL, size / PIC_SIZE, size / PIC_SIZE);
}

void pic_draw_user(int user, float x, float y, float size)
{
	const User *u = users_get(user);
	if (!u) return;
	Pic *p = u->pic[0] ? find(u->pic) : NULL;
	if (p && load(p)) {
		p->img.tex = &p->tex;
		C2D_DrawImageAt(p->img, x, y, 0.5f, NULL, size / PIC_SIZE, size / PIC_SIZE);
		return;
	}
	u32 h = 2166136261u;
	for (const char *s = u->name; *s; s++) h = (h ^ (u8)*s) * 16777619u;
	ui_round_rect(x, y, size, size, size * 0.14f,
	              C2D_Color32(0x50 + (h & 0x7f), 0x50 + ((h >> 8) & 0x7f), 0x50 + ((h >> 16) & 0x7f), 0xff));
	char init[2] = {u->name[0] ? u->name[0] : '?', 0};
	ui_text(init, x + size / 2, y + size * 0.18f, size / 40.0f, COL_TEXT, C2D_AlignCenter);
}

void pic_free(void)
{
	for (int i = 0; i < ntotal; i++)
		if (pics[i].ok) C3D_TexDelete(&pics[i].tex);
	ntotal = npics = 0;
}
