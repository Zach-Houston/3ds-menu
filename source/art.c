#include "art.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ALIAS_FILE MENU_DIR "/box/alias.txt" // art borrowed from another ROM name (read_aliases)
#define RING 4 // reads queued for the loader thread at once
#define ICON_SLOTS 16
#define ICON_LOADS_PER_FRAME 2 // an icon is a memcpy from RAM, no SD card read

enum { EMPTY, LOADING, READY };

typedef struct Pool Pool;

typedef struct {
	Pool *pool;
	int key;  // game index; -1 = empty
	int state;
	u32 used; // tick of the last frame it was asked for or drawn
	Game *game;
	u32 off;
	int iw, ih;
	bool ok;  // set by the loader thread
	C3D_Tex tex;
	Tex3DS_SubTexture sub;
	C2D_Image img;
} Slot;

typedef struct {
	u64 hash;
	u32 off, size;
} PakEntry;

struct Pool {
	const char *path; // for the FS service: MENU_DIR without "sdmc:"
	int w, h, fmt;    // fmt as in the .tex header: 0 RGB565, 1 RGBA8
	int count;        // slots
	Slot *slots;
	int ready;        // slots whose texture could be allocated
	Handle pak;
	bool open;
	PakEntry *entries; // the index, until art_index
	u32 entry_count;
};

// Sizes: art.h. Fronts: the grid shows up to 42 at once (6 rows of 7), 64 KB each. A GBA
// game's cartridge (ART_CART) comes from a pack of its own: the pictures are landscape.
#define POOL_GBACART ART_KINDS
#define POOLS (ART_KINDS + 1)
static Pool kinds[POOLS] = {
	[ART_FRONT] = {"/3ds/menu/box/front.pak", 256, 128, 0, 48},
	[ART_BACK] = {"/3ds/menu/box/back.pak", 256, 128, 0, 3},
	[ART_SPINE] = {"/3ds/menu/box/spine.pak", 32, 256, 0, 3},
	[ART_CART] = {"/3ds/menu/box/cart.pak", 128, 128, 1, 3},
	[POOL_GBACART] = {"/3ds/menu/box/gbacart.pak", 256, 128, 1, 3},
};

static Pool *pool_of(ArtKind k, const Game *g)
{
	return k == ART_CART && g->plat == PLAT_GBA ? &kinds[POOL_GBACART] : &kinds[k];
}

static int kind_of(const Pool *p) { return p == &kinds[POOL_GBACART] ? ART_CART : (int)(p - kinds); }

static Slot icons[ICON_SLOTS];
static u32 tick;
static int icon_loads;

// The loader thread reads the queued slots one after another. The main thread writes
// ring[pushed % RING] and then counts pushed up; the loader counts finished up after each
// read; the main thread takes them back in collect().
static Thread loader;
static LightEvent wake;
static volatile bool quit;
static Slot *ring[RING];
static u32 pushed, finished, collected;

static u16 rd16(const u8 *p) { return p[0] | p[1] << 8; }
static int bytes_of(const Pool *p) { return p->w * p->h * (p->fmt ? 4 : 2); }

static u64 fnv64(const char *s)
{
	u64 h = 0xcbf29ce484222325ULL;
	while (*s) h = (h ^ (u8)*s++) * 0x100000001b3ULL;
	return h;
}

// On the loader thread: one texture from its pack into its slot.
static bool read_slot(Slot *s)
{
	Pool *p = s->pool;
	u8 hdr[16];
	u32 got = 0;
	if (R_FAILED(FSFILE_Read(p->pak, &got, s->off, hdr, 16)) || got != 16 || memcmp(hdr, "MTX1", 4) ||
	    rd16(hdr + 4) != p->w || rd16(hdr + 6) != p->h || hdr[12] != p->fmt)
		return false;
	s->iw = rd16(hdr + 8);
	s->ih = rd16(hdr + 10);
	if (s->iw <= 0 || s->ih <= 0 || s->iw > p->w || s->ih > p->h) return false;
	u32 n = bytes_of(p);
	return R_SUCCEEDED(FSFILE_Read(p->pak, &got, s->off + 16, s->tex.data, n)) && got == n;
}

static void loader_main(void *arg)
{
	(void)arg;
	for (;;) {
		LightEvent_Wait(&wake);
		// Everything queued so far, then sleep until the next signal.
		u32 f;
		while (!quit && (f = finished) != __atomic_load_n(&pushed, __ATOMIC_ACQUIRE)) {
			Slot *s = ring[f % RING];
			s->ok = read_slot(s);
			__atomic_store_n(&finished, f + 1, __ATOMIC_RELEASE);
		}
		if (quit) return;
	}
}

static void set_image(Slot *s, int w, int h)
{
	s->sub.width = w;
	s->sub.height = h;
	s->sub.left = 0.0f;
	s->sub.top = 1.0f;
	s->sub.right = (float)w / s->tex.width;
	s->sub.bottom = 1.0f - (float)h / s->tex.height;
	s->img.tex = &s->tex;
	s->img.subtex = &s->sub;
}

static void open_pack(Pool *p)
{
	p->slots = calloc(p->count, sizeof(Slot));
	if (!p->slots) return;
	for (int i = 0; i < p->count; i++) {
		Slot *s = &p->slots[p->ready];
		if (!C3D_TexInit(&s->tex, p->w, p->h, p->fmt ? GPU_RGBA8 : GPU_RGB565)) break;
		C3D_TexSetFilter(&s->tex, GPU_LINEAR, GPU_LINEAR);
		s->pool = p;
		s->key = -1;
		p->ready++;
	}

	// The index; art_index uses it once and frees it.
	if (R_FAILED(FSUSER_OpenFileDirectly(&p->pak, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""),
	                                     fsMakePath(PATH_ASCII, p->path), FS_OPEN_READ, 0)))
		return;
	p->open = true;
	u8 hdr[16];
	u32 got = 0;
	if (R_SUCCEEDED(FSFILE_Read(p->pak, &got, 0, hdr, 16)) && got == 16 && !memcmp(hdr, "MPK1", 4)) {
		u32 n = hdr[4] | hdr[5] << 8 | hdr[6] << 16 | (u32)hdr[7] << 24;
		p->entries = n && n < 1000000 ? malloc(n * sizeof(PakEntry)) : NULL;
		if (p->entries && R_SUCCEEDED(FSFILE_Read(p->pak, &got, 16, p->entries, n * sizeof(PakEntry))) &&
		    got == n * sizeof(PakEntry))
			p->entry_count = n;
	}
	if (!p->entry_count) {
		free(p->entries);
		p->entries = NULL;
		FSFILE_Close(p->pak);
		p->open = false;
	}
}

void art_init(void)
{
	for (int i = 0; i < ICON_SLOTS; i++) icons[i].key = -1;
	for (int k = 0; k < POOLS; k++) open_pack(&kinds[k]);

	// Just above the main thread's priority: it wakes, asks the FS service for the data and
	// sleeps until it arrives, while the main thread keeps drawing.
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	LightEvent_Init(&wake, RESET_ONESHOT);
	loader = threadCreate(loader_main, NULL, 8 * 1024, prio > 0x18 ? prio - 1 : prio, -2, false);
}

// The pack's texture for the name hash h, or -1.
static s64 pak_find(const Pool *p, u64 h)
{
	u32 lo = 0, hi = p->entry_count;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		if (p->entries[mid].hash < h) lo = mid + 1;
		else hi = mid;
	}
	if (p->ready && lo < p->entry_count && p->entries[lo].hash == h && p->entries[lo].size == 16u + bytes_of(p))
		return p->entries[lo].off;
	return -1;
}

// ALIAS_FILE: "<ROM name>\t<another ROM name>" lines (# starts a comment): a game the art sets
// have nothing for (a European ROM swapped in for achievements, named differently from the US
// one) borrows the other's case art. Read once, at art_index. *n pairs of name hashes.
typedef struct { u64 from, to; } Alias;
static Alias *read_aliases(int *n)
{
	*n = 0;
	FILE *f = fopen(ALIAS_FILE, "r");
	if (!f) return NULL;
	Alias *a = NULL;
	int cap = 0;
	char line[600];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *tab = strchr(line, '\t');
		if (line[0] == '#' || !tab) continue;
		*tab = 0;
		if (*n == cap) {
			Alias *m = realloc(a, sizeof(Alias) * (cap = cap ? cap * 2 : 16));
			if (!m) break;
			a = m;
		}
		a[*n].from = fnv64(line);
		a[*n].to = fnv64(tab + 1);
		(*n)++;
	}
	fclose(f);
	return a;
}

void art_index(GameList *games)
{
	int na;
	Alias *alias = read_aliases(&na);
	for (int i = 0; i < games->count; i++) {
		Game *g = &games->g[i];
		char name[sizeof(g->stem) + 4];
		game_art_name(g, name, sizeof(name));
		u64 h = fnv64(name), other = 0;
		for (int a = 0; a < na; a++)
			if (alias[a].from == h) other = alias[a].to;
		g->art_none = 0;
		for (int k = 0; k < ART_KINDS; k++) {
			Pool *p = pool_of(k, g);
			s64 off = pak_find(p, h);
			if (off < 0 && other) off = pak_find(p, other);
			if (off >= 0) g->art_off[k] = (u32)off;
			else g->art_none |= 1 << k;
		}
	}
	free(alias);
	for (int k = 0; k < POOLS; k++) {
		free(kinds[k].entries);
		kinds[k].entries = NULL;
		kinds[k].entry_count = 0;
	}
}

void art_exit(void)
{
	if (loader) {
		quit = true;
		LightEvent_Signal(&wake);
		threadJoin(loader, U64_MAX);
		threadFree(loader);
		loader = NULL;
	}
	for (int k = 0; k < POOLS; k++) {
		Pool *p = &kinds[k];
		if (p->open) FSFILE_Close(p->pak);
		p->open = false;
		free(p->entries);
		p->entries = NULL;
		for (int i = 0; i < p->ready; i++) C3D_TexDelete(&p->slots[i].tex);
		free(p->slots);
		p->slots = NULL;
		p->ready = 0;
	}
	for (int i = 0; i < ICON_SLOTS; i++)
		if (icons[i].key >= 0) C3D_TexDelete(&icons[i].tex);
}

// Takes the finished reads back from the loader.
static void collect(void)
{
	u32 f = __atomic_load_n(&finished, __ATOMIC_ACQUIRE);
	for (; collected != f; collected++) {
		Slot *s = ring[collected % RING];
		if (s->ok) {
			C3D_TexFlush(&s->tex);
			set_image(s, s->iw, s->ih);
			s->state = READY;
		} else {
			s->game->art_none |= 1 << kind_of(s->pool); // a broken entry: don't ask again
			s->state = EMPTY;
			s->key = -1;
		}
	}
}

void art_frame(void)
{
	tick++;
	icon_loads = ICON_LOADS_PER_FRAME;
	collect();
}

static Slot *find(Slot *slots, int n, int key)
{
	for (int i = 0; i < n; i++)
		if (slots[i].key == key) return &slots[i];
	return NULL;
}

void art_want_kind(ArtKind k, Game *g, int i)
{
	Pool *p = pool_of(k, g);
	if (!art_has(k, g) || !loader) return;
	Slot *s = find(p->slots, p->ready, i);
	if (s) {
		s->used = tick;
		return;
	}
	collect();
	if (pushed - collected >= RING) return; // queue full; the nearest go first next frame
	// The least recently wanted slot, never one wanted this frame.
	Slot *v = NULL;
	for (int n = 0; n < p->ready; n++) {
		Slot *c = &p->slots[n];
		if (c->state == LOADING || (c->key >= 0 && c->used == tick)) continue;
		if (c->key < 0) { v = c; break; }
		if (!v || c->used < v->used) v = c;
	}
	if (!v) return;
	v->key = i;
	v->state = LOADING;
	v->used = tick;
	v->game = g;
	v->off = g->art_off[k];
	ring[pushed % RING] = v;
	__atomic_store_n(&pushed, pushed + 1, __ATOMIC_RELEASE);
	LightEvent_Signal(&wake);
}

const C2D_Image *art_get(ArtKind k, Game *g, int i)
{
	if (!art_has(k, g)) return NULL;
	Pool *p = pool_of(k, g);
	Slot *s = find(p->slots, p->ready, i);
	if (!s || s->state != READY) return NULL;
	s->used = tick;
	return &s->img;
}

const C2D_Image *art_icon(Game *g, int i)
{
	if (!g->icon) return NULL;
	Slot *s = find(icons, ICON_SLOTS, i);
	if (s) {
		s->used = tick;
		return &s->img;
	}
	if (icon_loads <= 0) return NULL;
	icon_loads--;
	s = &icons[0];
	for (int k = 0; k < ICON_SLOTS; k++) {
		if (icons[k].key < 0) { s = &icons[k]; break; }
		if (icons[k].used < s->used) s = &icons[k];
	}
	if (s->key >= 0) C3D_TexDelete(&s->tex);
	s->key = -1;
	if (!C3D_TexInit(&s->tex, 64, 64, GPU_RGB565)) return NULL;
	C3D_TexSetFilter(&s->tex, GPU_LINEAR, GPU_LINEAR);
	// The SMDH icon is already tiled: 6 rows of 8x8 tiles, 48 pixels wide. Copy each tile row
	// into the 64-wide texture, starting at its top.
	u16 *dst = (u16 *)s->tex.data;
	const u16 *src = g->icon;
	for (int row = 0; row < 6; row++) {
		memcpy(dst, src, 48 * 8 * sizeof(u16));
		src += 48 * 8;
		dst += 64 * 8;
	}
	C3D_TexFlush(&s->tex);
	set_image(s, 48, 48);
	s->key = i;
	s->used = tick;
	return &s->img;
}
