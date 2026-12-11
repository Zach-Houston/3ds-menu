#include "manual.h"
#include "menu.h"
#include "ui.h"
#include <dirent.h>
#include <errno.h>
#include <jpeglib.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define MAN_DIR MENU_DIR "/box/manual"
#define ZOOM_DIR MENU_DIR "/box/zoom"
#define TEX_SIZE 1024
#define LEVELS 5 // 1024 down to 64: the overview on the touchscreen uses the small ones

// Touchscreen
#define PANEL_X 10
#define PANEL_Y 25
#define PANEL_W 300
#define PANEL_H 156

enum { EMPTY, LOADING, READY };

typedef struct {
	u32 off, size;
	u16 w, h;
	u8 pages;
	u16 first; // its first page number
	u8 kind;   // SHEET_PAGE, or the box's front, back or cartridge (a zoom file)
} Sheet;

typedef struct {
	C3D_Tex tex;
	Tex3DS_SubTexture sub;
	C2D_Image img;
	int sheet;
	int state;
} Buf;

static const float zoom_mult[] = {1, 1.5f, 2, 3, 4};
static const char *zoom_label[] = {"Fit", "150%", "200%", "300%", "400%"};

static Game *game;
static char path[320];
static char title[128];
static Sheet *sheets;
static u8 *bad;         // sheets that couldn't be read
static int nsheets, npages;
static int cur, dir = 1;
static Buf bufs[2];
static int nbufs;       // textures allocated
static float cx, cy;    // the view's middle, in the sheet's pixels
static int zi;          // zoom_mult index
static bool dragging;

// The loader thread. Main: sets req/req_sheet, then signals. Loader: sets done 1 or -1.
static Thread thread;
static LightEvent wake;
static volatile bool quit;
static int req, req_sheet;
static int done;
static bool busy;
static u16 *lin, *lin2; // a decoded sheet, and a smaller level (linear RGB565)
static u8 *jpg;
static u32 jpg_cap;

static u8 morton[64]; // index inside an 8x8 tile of pixel (x, y): [y * 8 + x]

// ---- which games have one ----

static u64 fnv64(const char *s)
{
	u64 h = 0xcbf29ce484222325ULL;
	while (*s) h = (h ^ (u8)*s++) * 0x100000001b3ULL;
	return h;
}

static int cmp_u64(const void *a, const void *b)
{
	u64 x = *(const u64 *)a, y = *(const u64 *)b;
	return x < y ? -1 : x > y;
}

// Manuals and zooms sit in a subfolder by the name's first letter: box/zoom/m/<name>.zm
// (BUCKETS: a-z, "0" for a digit, "_" for anything else; tools/boxtool's bucket()). The 3DS's
// file system can't open files added late to a folder of thousands (2026-12-02: the GBA zooms
// renamed or copied into a 7,177-file folder came back 0xC8A04573, "invalid state", while
// listed; the same files in a small folder opened), so no folder may grow that big.
#define BUCKETS "abcdefghijklmnopqrstuvwxyz0_"

static char bucket_of(const char *name)
{
	char c = name[0];
	if (c >= 'A' && c <= 'Z') return c - 'A' + 'a';
	if (c >= 'a' && c <= 'z') return c;
	return c >= '0' && c <= '9' ? '0' : '_';
}

// Adds the hashed names of a folder's files ending in ext to *hashes.
static void scan_into(const char *dir, const char *ext, u64 **hashes, int *n, int *cap)
{
	DIR *d = opendir(dir);
	if (!d) return;
	struct dirent *e;
	while ((e = readdir(d))) {
		size_t len = strlen(e->d_name);
		char stem[256];
		size_t el = strlen(ext);
		if (len <= el || len - el >= sizeof(stem) || strcasecmp(e->d_name + len - el, ext)) continue;
		memcpy(stem, e->d_name, len - el);
		stem[len - el] = 0;
		if (*n == *cap) {
			u64 *m = realloc(*hashes, sizeof(u64) * (*cap = *cap ? *cap * 2 : 256));
			if (!m) break;
			*hashes = m;
		}
		(*hashes)[(*n)++] = fnv64(stem);
	}
	closedir(d);
}

// The hashed names of a folder's files ending in ext, sorted; *count of them. buckets: in its
// letter subfolders (BUCKETS) instead of the folder itself.
static u64 *scan(const char *dir, const char *ext, bool buckets, int *count)
{
	u64 *hashes = NULL;
	int n = 0, cap = 0;
	if (!buckets) scan_into(dir, ext, &hashes, &n, &cap);
	for (const char *b = BUCKETS; buckets && *b; b++) {
		char sub[96];
		snprintf(sub, sizeof(sub), "%s/%c", dir, *b);
		scan_into(sub, ext, &hashes, &n, &cap);
	}
	if (n) qsort(hashes, n, sizeof(u64), cmp_u64);
	*count = n;
	return hashes;
}

void manual_index(GameList *games)
{
	// One pass over each folder (opening each game's file would search the folder each time).
	// The achievement sets too (ra.h): MENU_DIR/ra/<stem>.lean.
	int nm, nz, nr;
	u64 *man = scan(MAN_DIR, ".man", true, &nm), *zoom = scan(ZOOM_DIR, ".zm", true, &nz);
	u64 *ra = scan(MENU_DIR "/ra", ".lean", false, &nr);
	for (int i = 0; i < games->count; i++) {
		char name[sizeof(games->g[i].stem) + 4];
		game_art_name(&games->g[i], name, sizeof(name)); // (a GBA ROM's "<stem>.gba")
		u64 h = fnv64(name), hs = fnv64(games->g[i].stem);
		games->g[i].manual = nm && bsearch(&h, man, nm, sizeof(u64), cmp_u64);
		games->g[i].zoom = nz && bsearch(&h, zoom, nz, sizeof(u64), cmp_u64);
		// (the sets stay by the bare name: only three names have a set on both systems)
		games->g[i].ra = nr && games->g[i].plat != PLAT_3DS && bsearch(&hs, ra, nr, sizeof(u64), cmp_u64);
	}
	free(man);
	free(zoom);
	free(ra);
}

// ---- the loader thread ----

// Why the last sheet couldn't be read (libjpeg's message, or a size mismatch): shown under
// "This page couldn't be read" (2026-12-02: a GBA zoom failed on hardware without saying why).
static char page_err[JMSG_LENGTH_MAX];

struct jerr {
	struct jpeg_error_mgr pub;
	jmp_buf jb;
};

static void on_jpeg_error(j_common_ptr c)
{
	longjmp(((struct jerr *)c->err)->jb, 1);
}

// A JPEG into dst (room for cap pixels) as RGB565, shrunk by denom (1, 2, 4 or 8: libjpeg does
// that while decoding, cheaply). Its size goes to *w, *h.
static bool decode_to(u16 *dst, u32 cap, const u8 *data, u32 size, int denom, int *w, int *h)
{
	struct jpeg_decompress_struct ci;
	struct jerr e;
	ci.err = jpeg_std_error(&e.pub);
	e.pub.error_exit = on_jpeg_error;
	if (setjmp(e.jb)) {
		(*e.pub.format_message)((j_common_ptr)&ci, page_err); // shown under "couldn't be read"
		jpeg_destroy_decompress(&ci);
		return false;
	}
	jpeg_create_decompress(&ci);
	jpeg_mem_src(&ci, data, size);
	jpeg_read_header(&ci, TRUE);
	ci.out_color_space = JCS_RGB565;
	ci.dct_method = JDCT_IFAST;
	ci.do_fancy_upsampling = FALSE;
	ci.dither_mode = JDITHER_NONE;
	ci.scale_num = 1;
	ci.scale_denom = denom;
	jpeg_start_decompress(&ci);
	*w = ci.output_width;
	*h = ci.output_height;
	if ((u32)*w * *h > cap) {
		snprintf(page_err, sizeof(page_err), "%dx%d is bigger than the reader's room", *w, *h);
		jpeg_destroy_decompress(&ci);
		return false;
	}
	while (ci.output_scanline < ci.output_height) {
		JSAMPROW row = (JSAMPROW)(dst + ci.output_scanline * *w);
		jpeg_read_scanlines(&ci, &row, 1);
	}
	jpeg_finish_decompress(&ci);
	jpeg_destroy_decompress(&ci);
	return true;
}

// A sheet's JPEG into lin, exactly w x h.
static bool decode(const u8 *data, u32 size, int w, int h)
{
	int ow, oh;
	if (!decode_to(lin, TEX_SIZE * TEX_SIZE, data, size, 1, &ow, &oh)) return false;
	if (ow == w && oh == h) return true;
	snprintf(page_err, sizeof(page_err), "the picture is %dx%d, its index says %dx%d", ow, oh, w, h);
	return false;
}

// Linear w x h into a tiled level tw x th, top row first like boxtool's textures; the last
// row and column repeat into the next 8 so linear filtering doesn't pull in black.
static void tile(u16 *dst, int tw, int th, const u16 *src, int w, int h)
{
	int pw = (w + 8) & ~7, ph = (h + 8) & ~7;
	if (pw > tw) pw = tw;
	if (ph > th) ph = th;
	for (int y = 0; y < ph; y++) {
		const u16 *row = src + (y < h ? y : h - 1) * w;
		u16 *trow = dst + (y >> 3) * (tw >> 3) * 64;
		const u8 *m = morton + (y & 7) * 8;
		for (int x = 0; x < pw; x++) trow[(x >> 3) * 64 + m[x & 7]] = row[x < w ? x : w - 1];
	}
}

// Half size, each pixel the average of four.
static void half(u16 *dst, const u16 *src, int w, int h, int *ow, int *oh)
{
	int w2 = (w + 1) / 2, h2 = (h + 1) / 2;
	for (int y = 0; y < h2; y++) {
		const u16 *r0 = src + 2 * y * w, *r1 = src + (2 * y + 1 < h ? 2 * y + 1 : 2 * y) * w;
		for (int x = 0; x < w2; x++) {
			int x1 = 2 * x + 1 < w ? 2 * x + 1 : 2 * x;
			u16 a = r0[2 * x], b = r0[x1], c = r1[2 * x], d = r1[x1];
			int r = ((a >> 11) + (b >> 11) + (c >> 11) + (d >> 11) + 2) >> 2;
			int g = (((a >> 5) & 63) + ((b >> 5) & 63) + ((c >> 5) & 63) + ((d >> 5) & 63) + 2) >> 2;
			int bl = ((a & 31) + (b & 31) + (c & 31) + (d & 31) + 2) >> 2;
			dst[y * w2 + x] = r << 11 | g << 5 | bl;
		}
	}
	*ow = w2;
	*oh = h2;
}

static void loader_main(void *arg)
{
	(void)arg;
	FILE *f = fopen(path, "rb");
	for (;;) {
		LightEvent_Wait(&wake);
		if (quit) break;
		Buf *b = &bufs[req];
		const Sheet *s = &sheets[req_sheet];
		bool read = f && s->size <= jpg_cap && fseek(f, s->off, SEEK_SET) == 0 && fread(jpg, 1, s->size, f) == s->size;
		if (!read) snprintf(page_err, sizeof(page_err), "couldn't read it from the SD card");
		bool ok = read && decode(jpg, s->size, s->w, s->h);
		if (ok) {
			int w = s->w, h = s->h;
			u16 *src = lin, *spare = lin2;
			for (int l = 0; l < LEVELS; l++) {
				int ts = TEX_SIZE >> l;
				tile(C3D_Tex2DGetImagePtr(&b->tex, l, NULL), ts, ts, src, w, h);
				if (l + 1 < LEVELS) {
					half(spare, src, w, h, &w, &h);
					u16 *t = src;
					src = spare;
					spare = t;
				}
			}
		}
		__atomic_store_n(&done, ok ? 1 : -1, __ATOMIC_RELEASE);
	}
	if (f) fclose(f);
}

static void init_morton(void)
{
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++)
			morton[y * 8 + x] = (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

// ---- the booklet's cover, for the box view ----

#define COVER_TEX 256
#define COVER_MAX_H 160 // decoded at most this tall: the booklet is drawn about 90 px tall

static Thread cov_thread;
static char cov_path[320];
static bool cov_japan;
static int cov_done; // set by the thread: 1 ready, -1 none
static bool cov_ready;
static C3D_Tex cov_tex;
static bool cov_tex_ok;
static Tex3DS_SubTexture cov_sub;
static C2D_Image cov_img;
static int cov_w, cov_h;

static void cover_main(void *arg)
{
	(void)arg;
	bool ok = false;
	FILE *f = fopen(cov_path, "rb");
	u8 hdr[32];
	u8 *data = NULL;
	u16 *pix = NULL;
	if (f && fread(hdr, 1, 32, f) == 32 && !memcmp(hdr, "MMN1", 4) && (hdr[4] | hdr[5] << 8) > 0) {
		const u8 *s = hdr + 16; // the first sheet
		u32 off = s[0] | s[1] << 8 | s[2] << 16 | (u32)s[3] << 24;
		u32 size = s[4] | s[5] << 8 | s[6] << 16 | (u32)s[7] << 24;
		int sh = s[10] | s[11] << 8;
		bool spread = s[12] == 2;
		int denom = 1;
		while (denom < 8 && sh / denom > COVER_MAX_H) denom *= 2;
		data = size < (4 << 20) ? malloc(size) : NULL;
		pix = malloc(COVER_TEX * 2 * COVER_TEX * 2);
		int w, h;
		if (data && pix && fseek(f, off, SEEK_SET) == 0 && fread(data, 1, size, f) == size &&
		    decode_to(pix, COVER_TEX * 2 * COVER_TEX, data, size, denom, &w, &h)) {
			// The front cover: a spread's right half (left for a Japanese booklet), in place.
			int x0 = 0, cw = w;
			if (spread) {
				cw = w / 2;
				x0 = cov_japan ? 0 : w - cw;
			}
			if (cw > COVER_TEX) cw = COVER_TEX;
			if (h > COVER_TEX) h = COVER_TEX;
			for (int y = 0; y < h; y++) memmove(pix + y * cw, pix + y * w + x0, cw * 2);
			tile(cov_tex.data, COVER_TEX, COVER_TEX, pix, cw, h);
			cov_w = cw;
			cov_h = h;
			ok = true;
		}
	}
	if (f) fclose(f);
	free(data);
	free(pix);
	__atomic_store_n(&cov_done, ok ? 1 : -1, __ATOMIC_RELEASE);
}

void manual_cover_start(Game *g)
{
	manual_cover_free();
	if (!g->manual) return;
	char name[sizeof(g->stem) + 4];
	game_art_name(g, name, sizeof(name));
	if ((size_t)snprintf(cov_path, sizeof(cov_path), MAN_DIR "/%c/%s.man", bucket_of(name), name) >= sizeof(cov_path)) return;
	cov_japan = strstr(g->stem, "(Japan") != NULL;
	init_morton();
	if (!C3D_TexInit(&cov_tex, COVER_TEX, COVER_TEX, GPU_RGB565)) return;
	cov_tex_ok = true;
	C3D_TexSetFilter(&cov_tex, GPU_LINEAR, GPU_LINEAR);
	cov_done = 0;
	cov_ready = false;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	cov_thread = threadCreate(cover_main, NULL, 32 * 1024, prio < 0x3F ? prio + 1 : prio, -2, false);
}

const C2D_Image *manual_cover(void)
{
	if (cov_ready) return &cov_img;
	if (!cov_thread || __atomic_load_n(&cov_done, __ATOMIC_ACQUIRE) != 1) return NULL;
	C3D_TexFlush(&cov_tex);
	cov_sub = (Tex3DS_SubTexture){cov_w, cov_h, 0, 1, (float)cov_w / COVER_TEX, 1 - (float)cov_h / COVER_TEX};
	cov_img = (C2D_Image){&cov_tex, &cov_sub};
	cov_ready = true;
	return &cov_img;
}

void manual_cover_free(void)
{
	if (cov_thread) {
		threadJoin(cov_thread, U64_MAX);
		threadFree(cov_thread);
		cov_thread = NULL;
	}
	if (cov_tex_ok) C3D_TexDelete(&cov_tex);
	cov_tex_ok = false;
	cov_ready = false;
}

// ---- opening and closing ----

// Why the last open_file() failed, for the status line (2026-12-02: a GBA game's zoom failed on
// hardware and the message didn't say where).
static char open_err[96];

const char *manual_open_error(void)
{
	return open_err;
}

// The status line shows open_err (short: it must fit the touchscreen); MENU_DIR/zoom_error.txt
// gets the whole story (2026-12-02: "Couldn't open the box's pictures" with the reason cut off).
static bool open_fail_n(const char *why, int nb, int ns)
{
	u32 lfree = linearSpaceFree() >> 10;
	snprintf(open_err, sizeof(open_err), "%s (%lu KB free)", why, (unsigned long)lfree);
	FILE *f = fopen(MENU_DIR "/zoom_error.txt", "a");
	if (f) {
		void *probe = malloc(TEX_SIZE * TEX_SIZE * 2); // could main memory give the decoder its 2 MB?
		fprintf(f, "%ld\t%s\t%s\tlinear_free_kb=%lu\tmain_2mb=%s\ttextures=%d\tsheets=%d\n", (long)time(NULL), path, why,
		        (unsigned long)lfree, probe ? "yes" : "no", nb, ns);
		free(probe);
		fclose(f);
	}
	return false;
}

static bool open_fail(const char *why)
{
	return open_fail_n(why, nbufs, nsheets);
}

// A manual or a zoom file (same format); start on the first sheet of kind start_kind, if any.
static bool open_file(Game *g, const char *folder, const char *ext, const char *what, int start_kind)
{
	open_err[0] = 0;
	char name[sizeof(g->stem) + 4];
	game_art_name(g, name, sizeof(name));
	if ((size_t)snprintf(path, sizeof(path), "%s/%c/%s%s", folder, bucket_of(name), name, ext) >= sizeof(path))
		return open_fail("name too long");
	FILE *f = fopen(path, "rb");
	if (!f) {
		// (2026-12-02: GBA zooms "no file" though the folder lists them.) errno, and the 3DS's
		// own file service opening the same name: it working there means the C library's file
		// slots ran out (a leak); failing there too gives the file system's own error code.
		int err = errno;
		Handle h = 0;
		Result rc = strncmp(path, "sdmc:", 5) ? -1 : FSUSER_OpenFileDirectly(&h, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""),
		                                                                     fsMakePath(PATH_ASCII, path + 5), FS_OPEN_READ, 0);
		if (R_SUCCEEDED(rc)) FSFILE_Close(h);
		// (0xC8A04573: the file sits too late in a folder too big for the 3DS: see BUCKETS)
		char why[64];
		snprintf(why, sizeof(why), "no file (errno %d, fs %08lX)", err, (unsigned long)rc);
		return open_fail(why);
	}
	u8 hdr[16];
	bool ok = fread(hdr, 1, 16, f) == 16 && !memcmp(hdr, "MMN1", 4);
	int n = ok ? hdr[4] | hdr[5] << 8 : 0;
	u8 *raw = n ? malloc(n * 16) : NULL;
	ok = ok && raw && fread(raw, 1, n * 16, f) == (size_t)n * 16;
	fclose(f);
	free(sheets);
	free(bad);
	sheets = ok ? calloc(n, sizeof(Sheet)) : NULL;
	bad = ok ? calloc(n, 1) : NULL;
	if (!sheets || !bad) {
		free(raw);
		return open_fail(ok ? "no memory for its list" : "file damaged");
	}
	nsheets = n;
	npages = 0;
	jpg_cap = 0;
	for (int i = 0; i < n; i++) {
		const u8 *p = raw + i * 16;
		Sheet *s = &sheets[i];
		s->off = p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
		s->size = p[4] | p[5] << 8 | p[6] << 16 | (u32)p[7] << 24;
		s->w = p[8] | p[9] << 8;
		s->h = p[10] | p[11] << 8;
		s->pages = p[12] == 2 ? 2 : 1;
		s->kind = p[13] <= SHEET_CART ? p[13] : SHEET_PAGE;
		s->first = npages + 1;
		npages += s->pages;
		if (!s->w || !s->h || s->w > TEX_SIZE || s->h > TEX_SIZE || s->size > 4 << 20) bad[i] = 1;
		else if (s->size > jpg_cap) jpg_cap = s->size;
	}
	free(raw);

	init_morton();
	lin = malloc(TEX_SIZE * TEX_SIZE * 2);
	lin2 = malloc(TEX_SIZE / 2 * TEX_SIZE / 2 * 2);
	jpg = malloc(jpg_cap ? jpg_cap : 1);
	nbufs = 0;
	for (int i = 0; i < 2; i++) {
		Buf *b = &bufs[i];
		C3D_TexInitParams p = {.width = TEX_SIZE, .height = TEX_SIZE, .maxLevel = LEVELS - 1,
		                       .format = GPU_RGB565, .type = GPU_TEX_2D, .onVram = false};
		if (!C3D_TexInitWithParams(&b->tex, NULL, p)) break;
		C3D_TexSetFilter(&b->tex, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetFilterMipmap(&b->tex, GPU_LINEAR);
		b->sheet = -1;
		b->state = EMPTY;
		nbufs++;
	}
	if (!lin || !lin2 || !jpg || nbufs < 1) {
		const char *why = nbufs < 1 ? "no graphics memory" : "no memory to decode";
		int nb = nbufs, ns = nsheets;
		manual_close(); // (frees what it got, so the log's free memory is what's left without it)
		return open_fail_n(why, nb, ns);
	}

	game = g;
	size_t t = 0;
	for (const char *p = g->name; *p && t < 90; p++) title[t++] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
	snprintf(title + t, sizeof(title) - t, "  \xC2\xB7  %s", what);
	cur = 0;
	for (int i = 0; i < nsheets; i++)
		if (sheets[i].kind == start_kind) {
			cur = i;
			break;
		}
	dir = 1;
	zi = 0;
	cx = cy = 0;
	dragging = false;
	busy = false;
	done = 0;
	quit = false;

	// Below the main thread: it decodes while the main thread waits for the next frame.
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	LightEvent_Init(&wake, RESET_ONESHOT);
	thread = threadCreate(loader_main, NULL, 32 * 1024, prio < 0x3F ? prio + 1 : prio, -2, false);
	if (!thread) {
		manual_close();
		return open_fail("couldn't start its reader");
	}
	return true;
}

bool manual_open(Game *g)
{
	return open_file(g, MAN_DIR, ".man", "MANUAL", SHEET_PAGE);
}

bool manual_open_zoom(Game *g, int kind)
{
	return open_file(g, ZOOM_DIR, ".zm", "BOX", kind);
}

void manual_close(void)
{
	if (thread) {
		quit = true;
		LightEvent_Signal(&wake);
		threadJoin(thread, U64_MAX);
		threadFree(thread);
		thread = NULL;
	}
	for (int i = 0; i < nbufs; i++) C3D_TexDelete(&bufs[i].tex);
	nbufs = 0;
	free(lin);
	free(lin2);
	free(jpg);
	lin = lin2 = NULL;
	jpg = NULL;
	free(sheets);
	free(bad);
	sheets = NULL;
	bad = NULL;
	nsheets = 0;
	game = NULL;
}

// ---- loading ----

static Buf *loaded(int sheet)
{
	for (int i = 0; i < nbufs; i++)
		if (bufs[i].sheet == sheet && bufs[i].state == READY) return &bufs[i];
	return NULL;
}

// Takes a finished sheet, then starts the next one: the current sheet, else the one after it
// the way the pages are turning. Called after C3D_FrameBegin, so the GPU is done with a
// texture reused here.
static void pump(void)
{
	if (busy) {
		int d = __atomic_load_n(&done, __ATOMIC_ACQUIRE);
		if (!d) return;
		Buf *b = &bufs[req];
		if (d > 0) {
			C3D_TexFlush(&b->tex);
			const Sheet *s = &sheets[b->sheet];
			b->sub.width = s->w;
			b->sub.height = s->h;
			b->sub.left = 0;
			b->sub.top = 1;
			b->sub.right = (float)s->w / TEX_SIZE;
			b->sub.bottom = 1 - (float)s->h / TEX_SIZE;
			b->img.tex = &b->tex;
			b->img.subtex = &b->sub;
			b->state = READY;
		} else {
			bad[b->sheet] = 1;
			b->state = EMPTY;
			b->sheet = -1;
		}
		done = 0;
		busy = false;
	}
	int want = cur;
	if (loaded(cur) || bad[cur]) {
		want = cur + dir;
		if (want < 0 || want >= nsheets || loaded(want) || bad[want] || nbufs < 2) return;
	}
	// A texture not showing the current sheet.
	int bi = 0;
	if (nbufs > 1 && bufs[0].sheet == cur && bufs[0].state == READY) bi = 1;
	Buf *b = &bufs[bi];
	b->sheet = want;
	b->state = LOADING;
	req = bi;
	req_sheet = want;
	busy = true;
	LightEvent_Signal(&wake);
}

// ---- the view ----

static int zoom_count(const Sheet *s)
{
	float fit = fminf(400.0f / s->w, 240.0f / s->h);
	int n = 1;
	while (n < 5 && fit * zoom_mult[n] <= 1.3f) n++; // up to a little past the scan's own size
	return n;
}

// The zoom (screen px per sheet px) and the view's size; keeps the middle inside the sheet.
static float view(const Sheet *s, float *vw, float *vh)
{
	if (zi >= zoom_count(s)) zi = zoom_count(s) - 1;
	float z = fminf(400.0f / s->w, 240.0f / s->h) * zoom_mult[zi];
	*vw = 400 / z;
	*vh = 240 / z;
	cx = *vw >= s->w ? s->w / 2.0f : fminf(fmaxf(cx, *vw / 2), s->w - *vw / 2);
	cy = *vh >= s->h ? s->h / 2.0f : fminf(fmaxf(cy, *vh / 2), s->h - *vh / 2);
	return z;
}

// The whole sheet in the touchscreen's panel.
static float panel_fit(const Sheet *s, float *ox, float *oy)
{
	float bs = fminf((PANEL_W - 8.0f) / s->w, (PANEL_H - 8.0f) / s->h);
	*ox = PANEL_X + (PANEL_W - s->w * bs) / 2;
	*oy = PANEL_Y + (PANEL_H - s->h * bs) / 2;
	return bs;
}

static void turn(int d)
{
	int to = cur + d;
	if (to < 0 || to >= nsheets) return;
	cur = to;
	dir = d;
	// The top of the new sheet, on the side you came in from (view() keeps it inside).
	cx = d > 0 ? 0 : 1e9f;
	cy = 0;
}

static bool in_rect(const touchPosition *t, int x, int y, int w, int h)
{
	return t->px >= x && t->px < x + w && t->py >= y && t->py < y + h;
}

// The user, 2026-11-30: "make L/R change pages and X/Y zoom in or out" (the D-pad only moves).
static const Chip chips[] = {
	{"L/R", "Page", KEY_R, false},
	{"X", "Zoom in", KEY_X, false},
	{"Y", "Zoom out", KEY_Y, false},
	{"+", "Move", 0, false},
	{"START", "Options", KEY_START, false},
	{"B", "Back", KEY_B, true},
};
#define NCHIPS 6

void manual_option(int act)
{
	if (!nsheets) return;
	if (act == ACT_M_FIRST) {
		cur = 0;
		cx = cy = 0;
	} else if (act == ACT_M_FIT) {
		zi = 0;
	}
}

CarouselAction manual_update(u32 down, u32 repeat, const touchPosition *touch)
{
	if (!nsheets) return ACT_BACK;
	u32 tapped = ui_chips_touch(chips, NCHIPS, down, touch);
	down |= tapped;
	repeat |= tapped;
	if (down & KEY_B) return ACT_BACK;
	if (down & KEY_START) {
		MenuItem items[3] = {
			{"The first page", NULL, ACT_M_FIRST, cur > 0},
			{"Fit the page", NULL, ACT_M_FIT, zi > 0},
			{"Back", "B", ACT_BACK, true},
		};
		menu_open("OPTIONS  \xC2\xB7  MANUAL", items, 3);
		return ACT_NONE;
	}
	// L/R turn the page (held: one after another), landing on its top left; X/Y zoom.
	if (repeat & KEY_R && cur < nsheets - 1) {
		turn(1);
		cx = cy = 0;
	}
	if (repeat & KEY_L && cur > 0) {
		turn(-1);
		cx = cy = 0;
	}
	const Sheet *s = &sheets[cur];
	int nz = zoom_count(s);
	if ((down & KEY_X) && zi < nz - 1) zi++;
	if ((down & KEY_Y) && zi > 0) zi--;

	// The D-pad and the Circle Pad move the view all four ways.
	float vw, vh, z = view(s, &vw, &vh);
	u32 held = hidKeysHeld();
	const float step = 5; // screen pixels a frame
	if (held & KEY_DLEFT) cx -= step / z;
	if (held & KEY_DRIGHT) cx += step / z;
	if (held & KEY_DUP) cy -= step / z;
	if (held & KEY_DDOWN) cy += step / z;
	circlePosition cp;
	hidCircleRead(&cp);
	if (abs(cp.dx) > 15) cx += cp.dx / 156.0f * 6 / z;
	if (abs(cp.dy) > 15) cy -= cp.dy / 156.0f * 6 / z;

	// a drag on the whole sheet: a shortcut for moving
	if ((down & KEY_TOUCH) && in_rect(touch, PANEL_X, PANEL_Y, PANEL_W, PANEL_H)) dragging = true;
	if (!(held & KEY_TOUCH)) dragging = false;
	if (dragging) { // the view's middle goes where you touch
		float ox, oy, bs = panel_fit(s, &ox, &oy);
		cx = (touch->px - ox) / bs;
		cy = (touch->py - oy) / bs;
	}
	view(s, &vw, &vh);
	return ACT_NONE;
}

static void pages_text(char *out, size_t size, const Sheet *s)
{
	static const char *kinds[] = {"", "FRONT", "BACK", "CARTRIDGE"};
	if (s->kind) snprintf(out, size, "%s", kinds[s->kind]);
	else if (s->pages == 2) snprintf(out, size, "PAGES %d\xE2\x80\x93%d", s->first, s->first + 1);
	else snprintf(out, size, "PAGE %d", s->first);
}

void manual_draw_top(void)
{
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, TOP_H, COL_BG_TOP_IN, COL_BG_TOP_IN, COL_BG_TOP_OUT, COL_BG_TOP_OUT);
	if (!nsheets) return;
	pump();
	const Sheet *s = &sheets[cur];
	float vw, vh, z = view(s, &vw, &vh);
	Buf *b = loaded(cur);
	if (b) {
		float x = TOP_W / 2 - cx * z, y = TOP_H / 2 - cy * z;
		ui_rect(x + 4, y + 6, s->w * z, s->h * z, C2D_Color32(0, 0, 0, 110));
		C2D_DrawImageAt(b->img, x, y, 0.5f, NULL, z, z);
	} else {
		ui_text(bad[cur] ? "This page couldn't be read" : "Loading...", TOP_W / 2, 112, 0.55f, COL_TEXT_DIM, C2D_AlignCenter);
		if (bad[cur]) {
			char why[JMSG_LENGTH_MAX + 32];
			const Sheet *s = &sheets[cur];
			snprintf(why, sizeof(why), "%s (%dx%d)", page_err[0] ? page_err : "its size is out of range", s->w, s->h);
			ui_text_fit(why, TOP_W / 2, 134, 0.4f, COL_TEXT_FAINT, C2D_AlignCenter, TOP_W - 20);
		}
	}
	// The header over the page.
	u32 shade = C2D_Color32(0x0c, 0x0f, 0x18, 0xe6), clear = C2D_Color32(0x0c, 0x0f, 0x18, 0);
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, 26, shade, shade, clear, clear);
	ui_text_fit(title, 12, 7, 0.42f, COL_TEXT_DIM, C2D_AlignLeft, 240);
	char right[48], pages[24];
	pages_text(pages, sizeof(pages), s);
	snprintf(right, sizeof(right), "%s  \xC2\xB7  %s", pages, zoom_label[zi]);
	ui_text(right, TOP_W - 12, 7, 0.42f, COL_TEXT_DIM, C2D_AlignRight);
}

void manual_draw_bottom(const char *status)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	if (!nsheets) return;
	const Sheet *s = &sheets[cur];
	char head[48], pages[24];
	pages_text(pages, sizeof(pages), s);
	if (s->kind) snprintf(head, sizeof(head), "%s  \xC2\xB7  %d OF %d", pages, cur + 1, nsheets);
	else snprintf(head, sizeof(head), "%s OF %d", pages, npages);
	ui_text(head, 14, 8, 0.38f, COL_TEXT_DIM, C2D_AlignLeft);
	ui_text(zoom_label[zi], BOT_W - 14, 8, 0.38f, COL_ACCENT, C2D_AlignRight);

	// The whole sheet, the view's box on it, the rest dimmed.
	ui_round_rect(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 8, COL_FOOTER);
	float ox, oy, bs = panel_fit(s, &ox, &oy), sw = s->w * bs, sh = s->h * bs;
	Buf *b = loaded(cur);
	if (b) C2D_DrawImageAt(b->img, ox, oy, 0.5f, NULL, bs, bs);
	else ui_rect(ox, oy, sw, sh, C2D_Color32(0x2a, 0x2e, 0x38, 0xff));
	float vw, vh, z = view(s, &vw, &vh);
	(void)z;
	float x0 = ox + (cx - vw / 2) * bs, y0 = oy + (cy - vh / 2) * bs;
	float x1 = x0 + vw * bs, y1 = y0 + vh * bs;
	float cx0 = fmaxf(x0, ox), cy0 = fmaxf(y0, oy), cx1 = fminf(x1, ox + sw), cy1 = fminf(y1, oy + sh);
	u32 dim = C2D_Color32(0x08, 0x0a, 0x10, 0x80);
	ui_rect(ox, oy, sw, cy0 - oy, dim);                    // above
	ui_rect(ox, cy1, sw, oy + sh - cy1, dim);              // below
	ui_rect(ox, cy0, cx0 - ox, cy1 - cy0, dim);            // left
	ui_rect(cx1, cy0, ox + sw - cx1, cy1 - cy0, dim);      // right
	float fx0 = fmaxf(x0, PANEL_X + 1), fy0 = fmaxf(y0, PANEL_Y + 1);
	float fx1 = fminf(x1, PANEL_X + PANEL_W - 1), fy1 = fminf(y1, PANEL_Y + PANEL_H - 1);
	ui_rect(fx0, fy0, fx1 - fx0, 1.5f, COL_ACCENT);
	ui_rect(fx0, fy1 - 1.5f, fx1 - fx0, 1.5f, COL_ACCENT);
	ui_rect(fx0, fy0, 1.5f, fy1 - fy0, COL_ACCENT);
	ui_rect(fx1 - 1.5f, fy0, 1.5f, fy1 - fy0, COL_ACCENT);
	float tw = ui_text_width(zoom_label[zi], 0.32f) + 6;
	ui_rect(fx1 - tw - 2, fy1 - 12, tw, 10, COL_ACCENT);
	ui_text(zoom_label[zi], fx1 - 5, fy1 - 12, 0.32f, COL_ACCENT_INK, C2D_AlignRight);

	if (status && *status) ui_text_fit(status, BOT_W / 2, PANEL_Y + PANEL_H - 14, 0.4f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	ui_chips(chips, NCHIPS);
}
