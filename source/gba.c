// GBA games inside the menu (gba.h, devdocs/gba.md).
//
// gpSP is a libretro core, so this is a small libretro frontend: the core asks for its options
// and memory map through env(), hands each frame to video() and its sound to audio_batch(), and
// reads the buttons through input_state(). The frame is tiled into a texture and drawn on the
// top screen; the touchscreen tells about the game and its achievements (the redesign's rule).
//
// gpSP's dynarec writes ARM code into two caches at fixed addresses just below 0x02000000,
// within branch range of its own code (cpu.h): its retro_init() maps heap memory there with
// svcControlProcessMemory, which Luma3DS lets the Homebrew Launcher's programs call
// (__ctr_svchax says it may). can_map() tries first; without it the core's interpreter runs.
#include "gba.h"
#include "libretro.h"
#include "lean.h"
#include "library.h"
#include "menu.h"
#include "pop.h"
#include "ra.h"
#include "raview.h"
#include "ui.h"
#include "users.h"
#include "sfx.h"
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define GBA_DIR      MENU_DIR "/gba"          // gba_bios.bin (optional: gpSP has its own), last.txt
#define GBA_LOG      GBA_DIR "/last.txt"      // the last session's figures (hardware tests)
#define GBA_W        240
#define GBA_H        160
#define TEX_SIZE     512                      // the frame doubled (480 x 320) fits
#define GBA_FPS      (16777216.0 / 280896.0)  // 59.73
#define SOUND_RATE   32768                    // gpsp_sound_rate (gba/build.sh fixes gpSP's PSG tick at it): half 65536's mixing
#define AUDIO_BUFS   8                        // a buffer an emulated frame (~549 stereo frames, 16.7 ms)
#define AUDIO_FRAMES 1024                     // a buffer's room
#define FRAME_SOUND  ((int)(SOUND_RATE / GBA_FPS)) // 548
#define AUDIO_AHEAD  (3 * FRAME_SOUND)        // the loop runs a frame only while less sound than this (50 ms) waits to play
#define AUDIO_LOW    FRAME_SOUND              // less than a frame's waiting: gpSP skips drawing the next (catching up)
#define WAIT_MAX_MS  100                      // the sound not moving (the DSP stopped): run anyway
#define FRAME_TICKS  ((u64)(SYSCLOCK_ARM11 / GBA_FPS)) // a GBA frame in CPU ticks
#define MAX_SKIP     2                        // frames not drawn in a row, at most (20 pictures a second at least)
#define CATCH_UP_MAX 6                        // further behind than this many frames: start the clock again
#define LEAN_HEAP    (1 << 20)                // tools/ralean's HEAP_GBA
#define HEAP_KEEP    (2 << 20)                // left to the menu while gpSP takes its ROM blocks
#define CACHES       ((10 << 20) + (512 << 10)) // gpSP's translation caches (gpsp_config.h)
#define SAVE_SIZE    0x20000                  // retro_get_memory_size(SAVE_RAM): the largest
#define SAVE_CHECK   30                       // frames between looks at the save
#define TOAST_FRAMES 270
#define TOASTS       4

enum { GA_RESUME = 1000, GA_ACH, GA_SCALE, GA_QUIT };
enum { M_PLAY, M_ACH };

unsigned int __ctr_svchax; // gpSP's 3ds/3ds_utils.h: the caches may be mapped (can_map)

// The dynarec's cache sync (gba/build.sh points gpSP's platform_cache_sync here): only the new
// code's lines (cachesync.s) when Luma3DS's Rosalina is there (its svcCustomBackdoor), else
// gpSP's own whole-cache sync. Big ranges: the whole cache (cheaper than line by line).
extern u32 gba_cs_range[2];
void gba_cache_range(void);
void ctr_flush_invalidate_cache(void); // gpSP's 3ds/3ds_utils.c
static int rosalina = -1;
static u32 cs_calls, cs_full;
static u64 cs_ticks;

void gpsp_host_cache_sync(void *base, void *end)
{
	u64 t0 = svcGetSystemTick();
	if (rosalina < 0) {
		s64 v;
		rosalina = R_SUCCEEDED(svcGetSystemInfo(&v, 0x10000, 0)) && GET_VERSION_MAJOR((u32)v) >= 8;
	}
	u32 len = (u32)end - (u32)base;
	if (rosalina && len <= 0x8000) {
		gba_cs_range[0] = (u32)base;
		gba_cs_range[1] = (u32)end;
		gba_cache_range();
	} else {
		ctr_flush_invalidate_cache();
		cs_full++;
	}
	cs_calls++;
	cs_ticks += svcGetSystemTick() - t0;
}

static Game *game;
static C3D_Tex tex[2];
static Tex3DS_SubTexture sub = {GBA_W * 2, GBA_H * 2, 0.0f, 1.0f, (float)GBA_W * 2 / TEX_SIZE, 1.0f - (float)GBA_H * 2 / TEX_SIZE};
static C2D_Image img[2];
// gpu2x (the usual way, 2026-12-01): the CPU copies the frame 1x into tex (256x256, a quarter
// of the 2x copy's writes, which cost 3.5 ms a frame on an Old 3DS), and the GPU doubles it,
// unfiltered, into big (512x512, a render target), drawn at 0.75 filtered for full height.
// Whether the GPU stores a picture it draws into a texture the same way up as the CPU's tiles
// is tested at the start (rtt_test); if the test can't tell, the CPU doubles as before.
#define TEX1_SIZE 256
static bool gpu2x;
static C3D_Tex big;
static C3D_RenderTarget *big_rt;
static Tex3DS_SubTexture sub1 = {GBA_W, GBA_H, 0.0f, 1.0f, (float)GBA_W / TEX1_SIZE, 1.0f - (float)GBA_H / TEX1_SIZE};
static Tex3DS_SubTexture sub_big;
static C2D_Image img_big;
static const char *rtt_result = "not tried";
static int tex_cur;           // the texture video() writes next
static int tex_show = -1;     // the one drawn
static bool new_frame;
// The frame is kept doubled, each GBA pixel a 2x2 block: GBA pixel (x, y)'s block starts at
// xtab[x] + ytab[y] in the tiled texture (its four texels are side by side in the tiles).
static u32 xtab[GBA_W], ytab[GBA_H];
// Screen: false, full height: the doubled frame drawn at 0.75 with linear filtering ("sharp
// bilinear": only the seams between pixels are softened, not the pixels, as a plain 1.5x
// stretch would); true, pixel-perfect: 1x, every pixel exact, black around it.
static bool sharp;

static u32 pad;               // the retropad's buttons held (1 << RETRO_DEVICE_ID_JOYPAD_*)
static bool dynarec;
static const u8 *iwram, *ewram; // from the core's memory map
static u8 *save, *save_prev;  // the core's save RAM, and what it was at the last look
static bool save_pending;     // changed at the last look: written once it holds still
static char save_path[224];

static bool audio_on;
static bool audio_ran;          // for the log: the sound started this session
static ndspWaveBuf wbuf[AUDIO_BUFS];
static s16 *abuf;
static int acur, afill;
static u32 dropped_frames;    // sound frames there was no room for
static retro_audio_buffer_status_callback_t buf_status;

static LEAN *lean;
static u8 *lean_heap;
static size_t lean_used;
static int session_unlocks;
static u32 lean_ticks_max, lean_ticks_sum, lean_frames;
typedef struct { int ach; int age; } Toast;
static Toast toasts[TOASTS];
static int ntoasts;
static int latest = -1;       // the set's index of this session's latest unlock

static FILE *log_f;
static u32 frames, drawn, skipped;
static u32 underruns;         // frames that found no sound waiting (it had run out: a gap)
static u32 starved;           // frames that found less than a frame's sound waiting
static u64 run_ticks;         // time the game ran (not paused): the session's real speed
static s32 main_prio = -1;    // the main thread's priority (ndsp's thread is 0x18)
static u32 dsp_frames0, dsp_dropped0; // ndsp's counters at the start
// Diagnostics (2026-12-01, "the audio is still bad"): the first CAP_SECS of gpSP's own sound,
// written to gba/sound.wav at the end (static in it: gpSP's; clean: the playing), and the sound
// waiting at each of the first QTRACE frames (stereo frames), into the log.
#define DIAG_SOUND 0   // 1: write them (off since 2026-12-01: the user found the sound clean)
#define CAP_SECS 10
#define CAP_FRAMES (CAP_SECS * SOUND_RATE)
#define QTRACE 600
static s16 *cap;
static u32 cap_n;
static u16 qtrace[QTRACE];
static u32 qtrace_n;
// Where a frame's time goes, for the log (ticks: the sum and the slowest): the core (with
// video() and the sound), drawing (the CPU's part, from C3D_FrameBegin), waiting for the sound.
typedef struct { u64 sum; u32 max, n; } Timing;
static Timing t_core, t_video, t_draw, t_wait;
static u32 speed_pct = 100, fps_shown;  // the last second's, for the touchscreen
static u64 win_start;
static u32 win_frames, win_drawn;

static void timing_put(Timing *t, u32 d)
{
	t->sum += d;
	if (d > t->max) t->max = d;
	t->n++;
}

static void timing_add(Timing *t, u64 since)
{
	timing_put(t, (u32)(svcGetSystemTick() - since));
}

// ---- the core's callbacks ----

static void core_log(enum retro_log_level level, const char *fmt, ...)
{
	if (!log_f || level < RETRO_LOG_WARN) return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(log_f, fmt, ap);
	va_end(ap);
}

static const char *var(const char *key)
{
	static const struct { const char *key, *value; } vars[] = {
		{"gpsp_bios", "auto"},           // GBA_DIR/gba_bios.bin if it's there, else the built-in one
		{"gpsp_boot_mode", "game"},
		{"gpsp_frameskip", "auto"},      // frames skipped when the sound runs short (an Old 3DS)
		{"gpsp_sound_rate", "32768"},
		{"gpsp_color_correction", "disabled"},
		{"gpsp_frame_mixing", "disabled"},
		{"gpsp_rtc", "auto"},
		{"gpsp_rumble", "disabled"},
	};
	if (!strcmp(key, "gpsp_drc")) return dynarec ? "enabled" : "disabled";
	for (size_t i = 0; i < sizeof(vars) / sizeof(vars[0]); i++)
		if (!strcmp(key, vars[i].key)) return vars[i].value;
	return NULL;
}

static bool env(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		v->value = var(v->key);
		return v->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
		*(const char **)data = GBA_DIR;
		return true;
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
		return true;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = core_log;
		return true;
	case RETRO_ENVIRONMENT_SET_MEMORY_MAPS: {
		const struct retro_memory_map *m = data;
		for (unsigned i = 0; i < m->num_descriptors; i++) {
			const struct retro_memory_descriptor *d = &m->descriptors[i];
			if (d->start == 0x3000000) iwram = (const u8 *)d->ptr + d->offset;
			if (d->start == 0x2000000) ewram = (const u8 *)d->ptr + d->offset;
		}
		return true;
	}
	case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK: {
		const struct retro_audio_buffer_status_callback *c = data;
		buf_status = c ? c->callback : NULL;
		return true;
	}
	case RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY:
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
		return true;
	default:
		return false;
	}
}

static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data) return; // a skipped frame: the last one stays up
	u64 t0 = svcGetSystemTick();
	if (gpu2x && w == GBA_W && h == GBA_H && !(pitch & 3)) {
		// 1x into a 256x256 texture, tile by tile in address order: a tile is 8x8 pixels, two
		// neighbours (x even, x + 1) side by side in it, so one 32-bit copy a pair (tile1x_off).
		static u32 off[32], off_pitch;
		const u32 p4 = pitch / 4;
		if (off_pitch != pitch) {
			// pair j of a tile (texels 2j, 2j + 1): j's bits are y0, x1, y1, x2, y2 (Morton order)
			for (int j = 0; j < 32; j++) {
				u32 y = (j & 1) | ((j >> 1) & 2) | ((j >> 2) & 4);
				u32 xpair = ((j >> 1) & 1) | ((j >> 2) & 2);
				off[j] = y * p4 + xpair;
			}
			off_pitch = pitch;
		}
		u32 *t = (u32 *)tex[tex_cur].data;
		for (unsigned ty = 0; ty < GBA_H / 8; ty++) {
			const u32 *row = (const u32 *)data + ty * 8 * p4;
			u32 *tr = t + ty * (TEX1_SIZE / 8) * 32;
			for (unsigned tx = 0; tx < GBA_W / 8; tx++, tr += 32) {
				const u32 *s = row + tx * 4;
				for (int j = 0; j < 32; j++) tr[j] = s[off[j]];
			}
		}
		new_frame = true;
		timing_add(&t_video, t0);
		return;
	}
	u64 *dst = (u64 *)tex[tex_cur].data;
	if (w == GBA_W && h == GBA_H) {
		// Tile by tile, each tile's 128 bytes in address order: the memory takes these writes in
		// bursts. (The first builds wrote row by row, every 8 bytes somewhere else in the
		// texture: 4.8 ms a frame on an Old 3DS, a third of the time the GBA frame has.)
		// A tile is 8x8 texels, 4x4 GBA pixels doubled; a pixel's 2x2 block is 4 texels in a
		// row, one 64-bit store, at the pixel's Morton index in the 4x4 (the xtab/ytab layout).
		const u64 K = 0x0001000100010001ULL;
		for (unsigned ty = 0; ty < GBA_H / 4; ty++) {
			const u16 *a = (const u16 *)((const u8 *)data + (ty * 4) * pitch);
			const u16 *b = (const u16 *)((const u8 *)a + pitch);
			const u16 *c = (const u16 *)((const u8 *)b + pitch);
			const u16 *d = (const u16 *)((const u8 *)c + pitch);
			u64 *t = dst + ty * (TEX_SIZE / 8) * 16;
			for (unsigned x = 0; x < GBA_W; x += 4, t += 16) {
				t[0] = a[x] * K;     t[1] = a[x + 1] * K;  t[2] = b[x] * K;     t[3] = b[x + 1] * K;
				t[4] = a[x + 2] * K; t[5] = a[x + 3] * K;  t[6] = b[x + 2] * K; t[7] = b[x + 3] * K;
				t[8] = c[x] * K;     t[9] = c[x + 1] * K;  t[10] = d[x] * K;    t[11] = d[x + 1] * K;
				t[12] = c[x + 2] * K; t[13] = c[x + 3] * K; t[14] = d[x + 2] * K; t[15] = d[x + 3] * K;
			}
		}
	} else { // (gpSP's frame is always 240x160)
		if (w > GBA_W) w = GBA_W;
		if (h > GBA_H) h = GBA_H;
		for (unsigned y = 0; y < h; y++) {
			const u16 *row = (const u16 *)((const u8 *)data + y * pitch);
			u32 yo = ytab[y];
			for (unsigned x = 0; x < w; x++) dst[(yo + xtab[x]) >> 2] = row[x] * 0x0001000100010001ULL;
		}
	}
	new_frame = true;
	timing_add(&t_video, t0);
}

static bool buf_busy(const ndspWaveBuf *b)
{
	return b->status == NDSP_WBUF_QUEUED || b->status == NDSP_WBUF_PLAYING;
}

// The sound gathered since the last: queued to play (after every emulated frame).
static void audio_submit(void)
{
	if (!audio_on || !afill) return;
	ndspWaveBuf *b = &wbuf[acur];
	DSP_FlushDataCache(b->data_pcm16, afill * 4);
	b->nsamples = afill;
	ndspChnWaveBufAdd(0, b);
	acur = (acur + 1) % AUDIO_BUFS;
	afill = 0;
}

static size_t audio_batch(const int16_t *data, size_t n)
{
	if (cap && cap_n < CAP_FRAMES) {
		size_t k = n < CAP_FRAMES - cap_n ? n : CAP_FRAMES - cap_n;
		memcpy(cap + cap_n * 2, data, k * 4);
		cap_n += k;
	}
	if (!audio_on) return n;
	size_t left = n;
	while (left) {
		ndspWaveBuf *b = &wbuf[acur];
		if (buf_busy(b)) { // every buffer waiting: only if the loop ran far ahead of the sound
			dropped_frames += left;
			break;
		}
		size_t k = AUDIO_FRAMES - afill;
		if (k > left) k = left;
		memcpy(b->data_pcm16 + afill * 2, data, k * 4);
		afill += k;
		data += k * 2;
		left -= k;
		if (afill == AUDIO_FRAMES) audio_submit();
	}
	return n;
}

static void audio_sample(int16_t l, int16_t r)
{
	int16_t s[2] = {l, r};
	audio_batch(s, 1);
}

static void input_poll(void) {}

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)index;
	if (port || device != RETRO_DEVICE_JOYPAD) return 0;
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return (int16_t)pad;
	return id < 16 ? (pad >> id) & 1 : 0;
}

static u32 pad_of(u32 held)
{
	static const struct { u32 key; int id; } map[] = {
		{KEY_A, RETRO_DEVICE_ID_JOYPAD_A}, {KEY_B, RETRO_DEVICE_ID_JOYPAD_B},
		{KEY_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT}, {KEY_START, RETRO_DEVICE_ID_JOYPAD_START},
		{KEY_UP, RETRO_DEVICE_ID_JOYPAD_UP}, {KEY_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN},
		{KEY_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT}, {KEY_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT},
		{KEY_L, RETRO_DEVICE_ID_JOYPAD_L}, {KEY_R, RETRO_DEVICE_ID_JOYPAD_R},
	};
	u32 p = 0;
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (held & map[i].key) p |= 1u << map[i].id;
	return p;
}

// ---- setting up ----

// Whether this program may map memory where gpSP's caches go: one page just below them, mapped
// and unmapped again.
static bool can_map(void)
{
	void *page = memalign(0x1000, 0x1000);
	if (!page) return false;
	u32 at = 0x02000000 - CACHES - 0x1000;
	Handle h;
	bool ok = false;
	if (R_SUCCEEDED(svcDuplicateHandle(&h, CUR_PROCESS_HANDLE))) {
		if (R_SUCCEEDED(svcControlProcessMemory(h, at, (u32)page, 0x1000, MEMOP_MAP, 7))) {
			ok = true;
			svcControlProcessMemory(h, at, (u32)page, 0x1000, MEMOP_UNMAP, 7);
		}
		svcCloseHandle(h);
	}
	free(page);
	return ok;
}

static void make_tables(void)
{
	for (int x = 0; x < GBA_W; x++) { // texel column 2x
		int t = 2 * x;
		xtab[x] = (t >> 3) * 64 + ((t & 1) | ((t & 2) << 1) | ((t & 4) << 2));
	}
	for (int y = 0; y < GBA_H; y++) { // texel row 2y
		int t = 2 * y;
		ytab[y] = (t >> 3) * (TEX_SIZE / 8) * 64 + (((t & 1) << 1) | ((t & 2) << 2) | ((t & 4) << 3));
	}
}

// The GPU draws a white bar across the top of big; where it lands in big's memory says which
// way up the GPU stores what it draws (the CPU's tiles: the picture's top row first, at v 1).
// big is in VRAM, which the CPU can't touch (build 31 wrote to it here: a data abort at every
// GBA start, 2026-12-02): the GPU draws the bar, then copies big into main memory to be read.
static bool rtt_test(void)
{
	u16 *m = linearAlloc(big.size);
	if (!m) {
		rtt_result = "cpu (no memory for the test)";
		return false;
	}
	memset(m, 0x80, big.size); // (0x8080: the copy didn't happen)
	GSPGPU_FlushDataCache(m, big.size);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(big_rt, 0);
	C2D_SceneBegin(big_rt);
	C2D_DrawRectSolid(0, 0, 0, TEX_SIZE, 16, C2D_Color32(0xff, 0xff, 0xff, 0xff));
	C3D_FrameEnd(0);
	C3D_FrameBegin(0); // waits for the GPU to finish the one above
	C3D_FrameEnd(0);
	// A raw copy of big's first row of tiles (8 rows, 8 KB): the bar (16 rows) is there if the
	// GPU stores the top first, the cleared colour if it stores it last. (Build 33 asked for the
	// whole 512 KB as one line; on hardware only its start arrived: "ffff 8080 8080".)
	const u32 row = TEX_SIZE * 8 * 2;
	C3D_SyncTextureCopy((u32 *)big.data, GX_BUFFER_DIM(row >> 4, 0), (u32 *)m, GX_BUFFER_DIM(row >> 4, 0), row,
	                    GX_TRANSFER_RAW_COPY(1));
	GSPGPU_InvalidateDataCache(m, row);
	u16 first = m[0], last = m[row / 2 - 1], mid = m[row / 4]; // all three inside that first row
	linearFree(m);
	bool same = first == last && first == mid;
	float h = (float)GBA_H * 2 / TEX_SIZE;
	if (same && first == 0xFFFF) { // the top first: as the CPU's
		sub_big = (Tex3DS_SubTexture){GBA_W * 2, GBA_H * 2, 0.0f, 1.0f, (float)GBA_W * 2 / TEX_SIZE, 1.0f - h};
		rtt_result = "gpu, top first";
	} else if (same && first != 0x8080) { // cleared: the bar is at the end, v counts the other way
		sub_big = (Tex3DS_SubTexture){GBA_W * 2, GBA_H * 2, 0.0f, 0.0f, (float)GBA_W * 2 / TEX_SIZE, h};
		rtt_result = "gpu, top last";
	} else {
		static char why[64];
		snprintf(why, sizeof(why), "cpu (test read %04x %04x %04x)", first, mid, last);
		rtt_result = why;
		return false;
	}
	img_big = (C2D_Image){&big, &sub_big};
	return true;
}

static void textures_free(void)
{
	C3D_FrameBegin(0); // waits for the GPU to be done with them
	C3D_FrameEnd(0);
	if (big_rt) C3D_RenderTargetDelete(big_rt);
	big_rt = NULL;
	if (big.data) C3D_TexDelete(&big);
	memset(&big, 0, sizeof(big));
	for (int i = 0; i < 2; i++)
		if (tex[i].data) C3D_TexDelete(&tex[i]);
	memset(tex, 0, sizeof(tex));
}

static bool textures(void)
{
	memset(tex, 0, sizeof(tex));
	memset(&big, 0, sizeof(big));
	big_rt = NULL;
	gpu2x = false;
	// (in VRAM: citro3d draws only into textures there; build 30 made it in main memory, so
	// the GPU never doubled and the log said "not tried")
	if (C3D_TexInitVRAM(&big, TEX_SIZE, TEX_SIZE, GPU_RGB565)) {
		big_rt = C3D_RenderTargetCreateFromTex(&big, GPU_TEXFACE_2D, 0, -1);
		if (!big_rt) rtt_result = "cpu (no render target)";
		gpu2x = big_rt && rtt_test();
		if (!gpu2x) textures_free();
	} else {
		rtt_result = "cpu (no VRAM for the GPU's texture)";
	}
	int size = gpu2x ? TEX1_SIZE : TEX_SIZE;
	for (int i = 0; i < 2; i++) {
		if (!C3D_TexInit(&tex[i], size, size, GPU_RGB565)) {
			textures_free();
			return false;
		}
		memset(tex[i].data, 0, tex[i].size);
		img[i] = (C2D_Image){&tex[i], gpu2x ? &sub1 : &sub};
	}
	return true;
}

static void set_filter(void)
{
	GPU_TEXTURE_FILTER_PARAM f = sharp || gpu2x ? GPU_NEAREST : GPU_LINEAR; // (gpu2x: big filters)
	for (int i = 0; i < 2; i++) C3D_TexSetFilter(&tex[i], f, f);
	if (gpu2x) C3D_TexSetFilter(&big, GPU_LINEAR, GPU_LINEAR);
}

// Before the top screen's scene: the frame doubled into big (full height with gpu2x).
static void prep_top(void)
{
	if (!gpu2x || sharp || tex_show < 0) return;
	C2D_SceneBegin(big_rt);
	C2D_DrawImageAt(img[tex_show], 0, 0, 0, NULL, 2, 2);
}

static void audio_start(void)
{
	audio_on = false;
	abuf = linearAlloc(AUDIO_BUFS * AUDIO_FRAMES * 4);
	if (!abuf) return;
	if (R_FAILED(ndspInit())) { // no sdmc:/3ds/dspfirm.cdc (Luma3DS: Rosalina, Miscellaneous, Dump DSP firmware)
		linearFree(abuf);
		abuf = NULL;
		return;
	}
	ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	ndspChnReset(0);
	ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE); // 32768 to the DSP's ~32728 Hz
	// The sound is the clock: it plays at a GBA's own rate and the loop keeps it fed.
	ndspChnSetRate(0, (float)SOUND_RATE);
	ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
	float mix[12] = {1.0f, 1.0f};
	ndspChnSetMix(0, mix);
	memset(wbuf, 0, sizeof(wbuf));
	for (int i = 0; i < AUDIO_BUFS; i++) wbuf[i].data_pcm16 = abuf + i * AUDIO_FRAMES * 2;
	acur = afill = 0;
	audio_on = true;
	audio_ran = true;
}

static void audio_stop(void)
{
	if (audio_on) {
		ndspChnReset(0);
		ndspExit();
	}
	if (abuf) linearFree(abuf);
	abuf = NULL;
	audio_on = false;
}

// Stereo frames queued and not played yet.
static int audio_queued(void)
{
	int n = 0;
	for (int i = 0; i < AUDIO_BUFS; i++)
		if (buf_busy(&wbuf[i])) n += wbuf[i].nsamples;
	n -= (int)ndspChnGetSamplePos(0); // into the one playing
	return n < 0 ? 0 : n;
}

// ---- the save ----

static void save_load(void)
{
	char path[240];
	users_path(users_current(), "gba", path, sizeof(path), true);
	mkdir(path, 0777); // u0's (users_path makes the others')
	char file[200];
	snprintf(file, sizeof(file), "gba/%.150s.sav", game->stem);
	users_path(users_current(), file, save_path, sizeof(save_path), true);
	FILE *f = fopen(save_path, "rb");
	if (!f) { // a write that didn't finish its rename
		snprintf(path, sizeof(path), "%s.new", save_path);
		f = fopen(path, "rb");
	}
	const User *me = users_get(users_current());
	if (!f && (!me || !strcmp(me->id, "u0"))) {
		// The first user's first time: another emulator's save beside the ROM ("<ROM>.sav"),
		// only read; from now on the menu's own copy is the one written.
		const char *dot = strrchr(game->path, '.');
		if (dot && (size_t)(dot - game->path) + 5 <= sizeof(path)) {
			snprintf(path, sizeof(path), "%.*s.sav", (int)(dot - game->path), game->path);
			f = fopen(path, "rb");
		}
	}
	if (f) {
		size_t n = fread(save, 1, SAVE_SIZE, f);
		(void)n; // a smaller file (another emulator's): the rest stays as the core left it
		fclose(f);
	}
	memcpy(save_prev, save, SAVE_SIZE);
	save_pending = false;
}

// Written beside the old one, which is then replaced: a power cut leaves one or the other.
static bool save_write(void)
{
	char tmp[240];
	snprintf(tmp, sizeof(tmp), "%s.new", save_path);
	FILE *f = fopen(tmp, "wb");
	if (!f) return false;
	bool ok = fwrite(save, 1, SAVE_SIZE, f) == SAVE_SIZE;
	ok = fclose(f) == 0 && ok;
	if (!ok) {
		remove(tmp);
		return false;
	}
	remove(save_path);
	return rename(tmp, save_path) == 0;
}

// Every SAVE_CHECK frames: a save that changed and then held still for a look is written (a
// game writes its save over several frames).
static void save_check(void)
{
	if (memcmp(save, save_prev, SAVE_SIZE)) {
		memcpy(save_prev, save, SAVE_SIZE);
		save_pending = true;
	} else if (save_pending) {
		if (save_write()) save_pending = false;
	}
}

// ---- achievements ----

static void *bump(void *ud, size_t n)
{
	(void)ud;
	n = (n + 7) & ~(size_t)7;
	if (lean_used + n > LEAN_HEAP) return NULL;
	void *p = lean_heap + lean_used;
	lean_used += n;
	return p;
}

typedef struct { const u8 *p; u32 left; } Rd;

static int rd(void *ud, void *buf, uint32_t n)
{
	Rd *r = ud;
	if (n > r->left) return -1;
	memcpy(buf, r->p, n);
	r->p += n;
	r->left -= n;
	return 0;
}

// RetroAchievements' GBA map: $0 IWRAM, $8000 EWRAM, $48000 the cartridge's save RAM.
static inline u8 peek8(u32 a)
{
	if (a < 0x8000) return iwram ? iwram[a] : 0;
	if (a < 0x48000) return ewram ? ewram[a - 0x8000] : 0;
	if (a < 0x58000) return save[a - 0x48000];
	return 0;
}

static uint32_t peek(uint32_t a, uint32_t n, void *ud)
{
	(void)ud;
	// The usual case, a value inside one region: read it straight (a byte at a time cost the
	// engine ~1.3 ms a frame in build 28's Kirby)
	const u8 *p = NULL;
	if (a + n <= 0x8000) p = iwram ? iwram + a : NULL;
	else if (a >= 0x8000 && a + n <= 0x48000) p = ewram ? ewram + (a - 0x8000) : NULL;
	else if (a >= 0x48000 && a + n <= 0x58000) p = save + (a - 0x48000);
	if (p) {
		switch (n) {
		case 1: return p[0];
		case 2: return p[0] | (uint32_t)p[1] << 8;
		case 4: return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
		}
	}
	uint32_t v = 0;
	for (uint32_t i = 0; i < n; i++) v |= (uint32_t)peek8(a + i) << (8 * i);
	return v;
}

static void unlocked(void *ud, uint32_t id, int ev)
{
	(void)ud;
	if (ev != LEAN_EV_TRIGGERED) return;
	for (int i = 0; i < lean_trigger_count(lean); i++)
		if (lean_trigger_id(lean, i) == id) lean_trigger_disable(lean, i);
	if (!ra_add_unlock(game, id)) return; // had it already
	session_unlocks++;
	int k = ra_find(id);
	if (k < 0) return;
	latest = k;
	if (ntoasts < TOASTS) toasts[ntoasts++] = (Toast){k, 0};
}

static void lean_start(void)
{
	lean = NULL;
	if (!game->ra || !ra_open(game)) return;
	char path[320];
	snprintf(path, sizeof(path), MENU_DIR "/ra/%s.lean", game->stem);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	u8 *blob = n > 0 && n < LEAN_HEAP ? malloc(n) : NULL;
	bool ok = blob && fread(blob, 1, n, f) == (size_t)n;
	fclose(f);
	lean_heap = ok ? malloc(LEAN_HEAP) : NULL;
	if (lean_heap) {
		lean_used = 0;
		Rd r = {blob, (u32)n};
		int e = lean_load(rd, &r, bump, NULL, &lean);
		if (e != LEAN_OK) {
			if (log_f) fprintf(log_f, "lean_load: %d\n", e);
			lean = NULL;
		}
	}
	free(blob);
	if (!lean) return;
	for (int i = 0; i < lean_trigger_count(lean); i++)
		if (ra_has_unlock(game, lean_trigger_id(lean, i))) lean_trigger_disable(lean, i);
}

static void lean_frame(void)
{
	if (!lean) return;
	u64 t = svcGetSystemTick();
	lean_do_frame(lean, peek, NULL, unlocked, NULL);
	u32 d = (u32)(svcGetSystemTick() - t);
	if (d > lean_ticks_max) lean_ticks_max = d;
	lean_ticks_sum += d;
	lean_frames++;
}

// ---- drawing ----

// An unlock, over the top of the touchscreen (the game's screen stays the game's): it drops
// down over the header for TOAST_FRAMES, then goes back up. One at a time, in order; while the
// pause menu or the achievements view has the touchscreen it waits.
static void draw_toast(void)
{
	if (!ntoasts) return;
	Toast *t = &toasts[0];
	const RaAch *a = ra_ach(t->ach);
	if (a) {
		float in = t->age < 12 ? t->age / 12.0f : t->age > TOAST_FRAMES - 12 ? (TOAST_FRAMES - t->age) / 12.0f : 1;
		float y = -50 + 54 * in;
		float w = BOT_W - 20, x = 10;
		ui_round_rect(x, y, w, 46, 7, C2D_Color32(0x0c, 0x0f, 0x18, 0xe8));
		ui_round_rect(x, y, w, 2, 1, COL_GOLD);
		const C2D_Image *b = ra_badge(t->ach, false);
		if (b) C2D_DrawImageAt(*b, x + 7, y + 7, 0, NULL, 1, 1);
		else ui_rect(x + 7, y + 7, 32, 32, COL_BUTTON);
		ui_text("ACHIEVEMENT UNLOCKED", x + 48, y + 6, 0.36f, COL_GOLD, C2D_AlignLeft);
		char pts[16];
		snprintf(pts, sizeof(pts), "%u", a->points);
		float left = ui_points_right(x + w - 8, y + 6, pts, 0.36f, COL_GOLD);
		(void)left;
		ui_text_fit(a->title, x + 48, y + 22, 0.5f, COL_TEXT, C2D_AlignLeft, w - 56);
	}
	if (++t->age >= TOAST_FRAMES) {
		memmove(toasts, toasts + 1, sizeof(Toast) * (ntoasts - 1));
		ntoasts--;
	}
}

static void draw_top(void)
{
	if (tex_show < 0) return;
	float s1 = gpu2x ? 1.0f : 0.5f; // tex at 1x: gpu2x's is 1x, the CPU's doubled
	if (sharp) C2D_DrawImageAt(img[tex_show], (TOP_W - GBA_W) / 2, (TOP_H - GBA_H) / 2, 0, NULL, s1, s1);
	else C2D_DrawImageAt(gpu2x ? img_big : img[tex_show], (TOP_W - GBA_W * 1.5f) / 2, 0, 0, NULL, 0.75f, 0.75f);
}

static const Chip play_chips[] = {
	{"X", "Menu", KEY_X, true},
};

static void draw_bottom(void)
{
	char s[160];
	ui_text("GAME BOY ADVANCE  \xC2\xB7  PLAYING", 14, 9, 0.38f, COL_TEXT_DIM, C2D_AlignLeft);
	ui_status(BOT_W - 14, 9, 0.38f, COL_TEXT_DIM, true);// (drawn again each second: the line below's time)
	ui_text_fit(game->name, 14, 24, 0.62f, COL_TEXT, C2D_AlignLeft, BOT_W - 28);
	float y = 58;
	if (ra_is_open(game) && ra_count()) {
		int got = ra_unlocked(), total = ra_count();
		ui_text("ACHIEVEMENTS", 14, y, 0.38f, COL_TEXT_DIM, C2D_AlignLeft);
		char pts[48], a[16], b[16];
		ui_number(a, sizeof(a), ra_points_got());
		ui_number(b, sizeof(b), ra_points());
		snprintf(pts, sizeof(pts), "%s / %s", a, b);
		ui_points_right(BOT_W - 14, y, pts, 0.38f, COL_GOLD);
		bool mastered = got >= total;
		ui_bar_color(14, y + 18, BOT_W - 28, got, total, mastered ? COL_GOLD : COL_GOT);
		snprintf(s, sizeof(s), "%d of %d unlocked%s", got, total, mastered ? "  \xC2\xB7  MASTERED" : "");
		ui_text(s, 14, y + 26, 0.45f, mastered ? COL_GOLD : COL_TEXT_SOFT, C2D_AlignLeft);
		y += 52;
		if (!lean) {
			ui_text("Achievements couldn't start for this game.", 14, y, 0.42f, COL_TEXT_FAINT, C2D_AlignLeft);
		} else if (latest >= 0) {
			const RaAch *l = ra_ach(latest);
			ui_text("LATEST", 14, y, 0.36f, COL_TEXT_DIM, C2D_AlignLeft);
			const C2D_Image *bd = ra_badge(latest, false);
			if (bd) C2D_DrawImageAt(*bd, 14, y + 14, 0, NULL, 1, 1);
			else ui_rect(14, y + 14, 32, 32, COL_BUTTON);
			ui_text_fit(l->title, 54, y + 13, 0.48f, COL_TEXT, C2D_AlignLeft, BOT_W - 68);
			ui_text_fit(l->desc, 54, y + 31, 0.38f, COL_TEXT_DIM, C2D_AlignLeft, BOT_W - 68);
		} else {
			ui_text("Unlocks show up here as they happen.", 14, y, 0.42f, COL_TEXT_FAINT, C2D_AlignLeft);
		}
	} else {
		ui_text("No achievement set for this game.", 14, y, 0.45f, COL_TEXT_FAINT, C2D_AlignLeft);
	}
	u32 secs = (u32)(frames / GBA_FPS);
	snprintf(s, sizeof(s), "Playing %lu:%02lu  \xC2\xB7  speed %lu%%  \xC2\xB7  %lu fps%s", (unsigned long)(secs / 60), (unsigned long)(secs % 60),
	         (unsigned long)speed_pct, (unsigned long)fps_shown, audio_on ? "" : "  \xC2\xB7  no sound");
	ui_text(s, 14, 166, 0.36f, COL_TEXT_FAINT, C2D_AlignLeft);
	ui_chips(play_chips, 1);
	draw_toast();
}

static void open_pause(void)
{
	static char scale[48];
	snprintf(scale, sizeof(scale), "Screen: %s", sharp ? "pixel-perfect (1\xC3\x97)" : "full height (1.5\xC3\x97, sharp)");
	MenuItem items[] = {
		{"Resume", "B", GA_RESUME, true},
		{"Achievements", NULL, GA_ACH, ra_is_open(game) && ra_count() > 0},
		{scale, NULL, GA_SCALE, true},
		{"Save and quit", NULL, GA_QUIT, true},
	};
	char title[140];
	snprintf(title, sizeof(title), "PAUSED  \xC2\xB7  %.100s", game->name);
	menu_open(title, items, 4);
}

// ---- the session ----

static void put32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// gba/sound.wav: the capture as a 16-bit stereo WAV.
static void write_capture(void)
{
	if (!cap) return;
	if (cap_n) {
		FILE *f = fopen(GBA_DIR "/sound.wav", "wb");
		if (f) {
			u8 h[44];
			memcpy(h, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x02\0\0\0\0\0\0\0\0\0\x04\0\x10\0data\0\0\0\0", 44);
			put32(h + 4, 36 + cap_n * 4);
			put32(h + 24, SOUND_RATE);
			put32(h + 28, SOUND_RATE * 4);
			put32(h + 40, cap_n * 4);
			fwrite(h, 1, 44, f);
			fwrite(cap, 4, cap_n, f);
			fclose(f);
		}
	}
	linearFree(cap);
	cap = NULL;
}

static void write_stats(FILE *log_f)
{
	fprintf(log_f, "picture\t%s\n", rtt_result);
	if (run_ticks) {
		double s = (double)run_ticks / SYSCLOCK_ARM11;
		fprintf(log_f, "run_seconds\t%.1f\nspeed_pct\t%.1f\nstarved\t%lu\n", s, frames / s / GBA_FPS * 100,
		        (unsigned long)starved);
	}
	// The sound side: a DSP frame is 160 samples (4.9 ms, ~204.6 a second, paused or not);
	// dropped: frames the DSP had no answer for in time from ndsp's thread (a gap each).
	fprintf(log_f, "main_prio\t0x%lx\n", (long)main_prio);
	if (audio_ran)
		fprintf(log_f, "dsp_frames\t%lu\ndsp_dropped\t%lu\n", (unsigned long)(ndspGetFrameCount() - dsp_frames0),
		        (unsigned long)(ndspGetDroppedFrames() - dsp_dropped0));
	fprintf(log_f, "cache_syncs\t%lu\ncache_full\t%lu\ncache_us\t%lu\nrosalina\t%d\n", (unsigned long)cs_calls,
	        (unsigned long)cs_full, (unsigned long)(cs_ticks / CPU_TICKS_PER_USEC), rosalina);
	if (DIAG_SOUND && qtrace_n) {
		fputs("queue", log_f);
		for (u32 i = 0; i < qtrace_n; i++) fprintf(log_f, "%c%u", i ? ',' : '\t', qtrace[i]);
		fputc('\n', log_f);
	}
	fprintf(log_f, "frames\t%lu\ndrawn\t%lu\nskipped\t%lu\nsound_dropped\t%lu\nunderruns\t%lu\nsound\t%s\n",
	        (unsigned long)frames, (unsigned long)drawn, (unsigned long)skipped, (unsigned long)dropped_frames,
	        (unsigned long)underruns, audio_ran ? "on" : "off");
	// microseconds: the average and the slowest (a GBA frame has 16,742)
	const struct { const char *name; const Timing *t; } parts[] = {
		{"core", &t_core}, {"video", &t_video}, {"draw", &t_draw}, {"wait", &t_wait},
	};
	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++)
		if (parts[i].t->n)
			fprintf(log_f, "%s_us_avg\t%.0f\n%s_us_max\t%lu\n", parts[i].name,
			        (double)parts[i].t->sum / parts[i].t->n / CPU_TICKS_PER_USEC, parts[i].name,
			        (unsigned long)(parts[i].t->max / CPU_TICKS_PER_USEC));
	if (lean_frames)
		fprintf(log_f, "lean_us_max\t%lu\nlean_us_avg\t%.1f\nlean_heap\t%lu\nunlocks\t%d\n",
		        (unsigned long)(lean_ticks_max / CPU_TICKS_PER_USEC), (double)lean_ticks_sum / lean_frames / CPU_TICKS_PER_USEC,
		        (unsigned long)lean_used, session_unlocks);
}

// gba/now.txt: the figures so far, each time the pause menu opens (a session that never gets
// back to the menu, the game closed from HOME or the 3DS switched off, leaves no last.txt).
static void write_snapshot(void)
{
	if (cap && cap_n >= CAP_FRAMES) write_capture();
	FILE *f = fopen(GBA_DIR "/now.txt", "w");
	if (!f) return;
	fprintf(f, "rom\t%s\ndynarec\t%s\n", game->stem, dynarec ? "on" : "off");
	write_stats(f);
	fclose(f);
}

static void write_log(void)
{
	write_capture();
	s32 now_prio;
	if (main_prio >= 0 && R_SUCCEEDED(svcGetThreadPriority(&now_prio, CUR_THREAD_HANDLE)) && now_prio != main_prio)
		svcSetThreadPriority(CUR_THREAD_HANDLE, main_prio); // the menu's own again
	if (!log_f) return;
	write_stats(log_f);
	fclose(log_f);
	log_f = NULL;
}

bool gba_play(Game *g, C3D_RenderTarget *top, C3D_RenderTarget *bot, char *status, size_t status_size)
{
	game = g;
	status[0] = 0;
	mkdir(GBA_DIR, 0777);
	log_f = fopen(GBA_LOG, "w");
	if (log_f) fprintf(log_f, "rom\t%s\n", g->stem);
	frames = drawn = skipped = dropped_frames = underruns = starved = 0;
	run_ticks = 0;
	cs_calls = cs_full = 0;
	cs_ticks = 0;
	cap_n = qtrace_n = 0;
	// ndsp's thread (0x18) must answer the DSP every 4.9 ms, so it has to be able to preempt
	// the emulation: the main thread no higher than 0x30 while a game runs.
	svcGetThreadPriority(&main_prio, CUR_THREAD_HANDLE);
	if (main_prio < 0x30) svcSetThreadPriority(CUR_THREAD_HANDLE, 0x30);
	cap = DIAG_SOUND ? linearAlloc(CAP_FRAMES * 4) : NULL; // (1.3 MB; none: no capture)
	memset(&t_core, 0, sizeof(Timing));
	t_video = t_draw = t_wait = t_core;
	speed_pct = 100;
	fps_shown = 0;
	win_start = svcGetSystemTick();
	win_frames = win_drawn = 0;
	audio_ran = false;
	lean_ticks_max = lean_ticks_sum = lean_frames = 0;
	session_unlocks = 0;
	ntoasts = 0;
	latest = -1;
	iwram = ewram = NULL;
	buf_status = NULL;
	tex_cur = 0;
	tex_show = -1;
	sharp = lib_get("gba.sharp", 0);
	ra_set_user(users_current()); // the unlocks go to the one playing (start_user does it too)
	osSetSpeedupEnable(true); // a New 3DS's faster clock (nothing on the Old)
	make_tables();

	save_prev = malloc(SAVE_SIZE);
	if (!save_prev || !textures()) {
		free(save_prev);
		snprintf(status, status_size, "Not enough memory to start the game");
		write_log();
		return true;
	}
	set_filter();
	lean_start(); // its memory before gpSP takes what's left

	// The dynarec, if the caches can be mapped and there's room for them.
	dynarec = can_map();
	void *probe = dynarec ? malloc(CACHES + HEAP_KEEP) : NULL;
	if (!probe) dynarec = false;
	free(probe);
	__ctr_svchax = dynarec;
	if (log_f) {
		fprintf(log_f, "dynarec\t%s\n", dynarec ? "on" : "off (couldn't map the caches)");
		fflush(log_f); // (a session that never ends still says which game it was)
	}

	retro_set_environment(env);
	retro_set_video_refresh(video);
	retro_set_audio_sample(audio_sample);
	retro_set_audio_sample_batch(audio_batch);
	retro_set_input_poll(input_poll);
	retro_set_input_state(input_state);
	// retro_init() takes 1 MB ROM blocks until the heap runs out: HEAP_KEEP stays the menu's.
	void *keep = malloc(HEAP_KEEP);
	retro_init();
	free(keep);
	struct retro_game_info info = {g->path, NULL, 0, NULL};
	if (!retro_load_game(&info)) {
		retro_deinit();
		snprintf(status, status_size, "Couldn't start %.80s (gba/last.txt says why)", g->name);
		goto out;
	}
	save = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	save_load();
	audio_start();
	dsp_frames0 = ndspGetFrameCount();
	dsp_dropped0 = ndspGetDroppedFrames();

	int mode = M_PLAY;
	bool close_ach = false, quit = false, system_quit = false;
	bool pending = false;   // a picture the core made, not drawn yet
	bool redraw = true;     // both screens drawn whole (the start, after a pause)
	bool bot_dirty = false; // the touchscreen drawn again (a toast just ended)
	bool fed = false;       // sound was waiting at the last frame (for underruns)
	u32 last_vb = C3D_FrameCounter(0) - 1, run_vb = last_vb, bot_secs = ~0u;
	u64 wait_since = 0;     // when the loop began waiting for the sound to play
	bool ran = false;       // the last time round ran the game too (for run_ticks)
	u64 run_tick = 0;
	u64 due = 0;            // when the next frame is due by the clock (0: from now)
	int skip_run = 0;       // frames not drawn in a row
	while (!quit) {
		if (!aptMainLoop()) {
			system_quit = true;
			break;
		}
		hidScanInput();
		u32 down = hidKeysDown(), repeat = hidKeysDownRepeat(), held = hidKeysHeld();
		touchPosition touch;
		hidTouchRead(&touch);
		bool run = false;
		if (pop_active()) {
			sfx_keys(down, repeat, SFX_CTX_OVERLAY);
			pop_update(down, repeat, &touch);
		} else if (menu_active()) {
			sfx_keys(down, repeat, SFX_CTX_OVERLAY);
			int a = menu_update(down, repeat, &touch);
			if (mode == M_ACH) { // the achievements view's own Options
				if (a == ACT_BACK || a == ACT_PLAY) { close_ach = true; mode = M_PLAY; }
				else if (a == ACT_SORT) raview_open_sort();
			} else if (a == GA_ACH) {
				if (raview_enter(g)) mode = M_ACH;
			} else if (a == GA_SCALE) {
				sharp = !sharp;
				lib_set("gba.sharp", sharp);
				set_filter();
				open_pause();
			} else if (a == GA_QUIT) {
				quit = true;
			}
		} else if (mode == M_ACH) {
			sfx_keys(down, repeat, SFX_CTX_SCREEN);
			CarouselAction a = raview_update(down, repeat, &touch);
			if (a == ACT_BACK || a == ACT_PLAY) { close_ach = true; mode = M_PLAY; }
			else if (a == ACT_SORT) raview_open_sort();
		} else {
			down |= ui_chips_touch(play_chips, 1, down, &touch);
			if (down & KEY_X) {
				sfx_play(SFX_OPEN); // (the game's own buttons make no menu sound)
				open_pause();
				write_snapshot();
			}
			else run = true;
		}
		if (audio_on && ndspChnIsPaused(0) != !run) ndspChnSetPaused(0, !run);

		if (run) {
			// The sound is the clock, not the screens: a frame runs whenever less than
			// AUDIO_AHEAD of sound waits to play, and its picture is drawn at the next refresh
			// without waiting for it (waiting cost a whole refresh whenever a frame took a little
			// longer than one: the game fell to 2/3 speed and the sound ran dry, the static).
			u64 tick = svcGetSystemTick();
			if (ran) run_ticks += tick - run_tick;
			run_tick = tick;
			ran = true;
			u32 vb = C3D_FrameCounter(0);
			bool fresh = vb != last_vb; // at most one picture a refresh
			u32 secs = (u32)(frames / GBA_FPS);
			bool want_top = fresh && (pending || redraw);
			bool want_bot = fresh && (redraw || bot_dirty || ntoasts || secs != bot_secs);
			if (!want_top && !want_bot) {
				// A frame is due every 1 / 59.73 s by the clock (due). Early: wait, unless the
				// sound is about to run out. Late by over half a frame (or the sound short): gpSP
				// runs the next frame without drawing it, at most MAX_SKIP in a row, so the game
				// keeps a GBA's speed on an Old 3DS at fewer pictures a second. (Builds 27-29 went
				// by the sound alone, but the sound slowed down with the game: nothing skipped.)
				u64 now = svcGetSystemTick();
				int q = audio_on ? audio_queued() : 0;
				bool sound_low = audio_on && q < AUDIO_LOW && fed;
				if (!due || now > due + CATCH_UP_MAX * FRAME_TICKS) due = now; // the start, a pause, a long stall
				bool ahead = audio_on ? (now < due || q >= 2 * AUDIO_AHEAD) && !sound_low : vb == run_vb;
				if (ahead) {
					if (!wait_since) wait_since = now;
					if (now - wait_since < (u64)(WAIT_MAX_MS * CPU_TICKS_PER_MSEC)) {
						svcSleepThread(1000000); // 1 ms
						continue;
					}
				}
				timing_put(&t_wait, wait_since ? (u32)(now - wait_since) : 0);
				wait_since = 0;
				if (now - win_start >= SYSCLOCK_ARM11) { // the last second's speed
					double s = (double)(now - win_start) / SYSCLOCK_ARM11;
					speed_pct = (u32)(win_frames / s / GBA_FPS * 100 + 0.5);
					fps_shown = (u32)(win_drawn / s + 0.5);
					win_start = now;
					win_frames = win_drawn = 0;
				}
				pad = pad_of(held);
				bool late = now > due + FRAME_TICKS / 2 || sound_low;
				bool skip = late && skip_run < MAX_SKIP;
				if (audio_on) {
					if (fed) { // (from the first sound on)
						underruns += !q;
						starved += q < AUDIO_LOW;
					}
					fed = fed || q > 0;
					if (qtrace_n < QTRACE) qtrace[qtrace_n++] = q > 0xFFFF ? 0xFFFF : q;
				}
				// gpSP's "auto" frameskip skips the frame it's told an underrun is likely for
				if (buf_status) buf_status(true, skip ? 0 : 100, skip);
				new_frame = false;
				u64 t0 = svcGetSystemTick();
				retro_run();
				audio_submit();
				timing_add(&t_core, t0);
				due += FRAME_TICKS;
				run_vb = vb;
				frames++;
				win_frames++;
				if (new_frame) { // drawn at the next refresh, or replaced by a newer one
					pending = true;
					skip_run = 0;
				} else {
					skipped++;
					skip_run++;
				}
				new_frame = false;
				lean_frame();
				if (frames % SAVE_CHECK == 0) save_check();
				continue;
			}
			u64 t0 = svcGetSystemTick();
			if (want_top && pending) {
				// the rows of tiles the frame fills (1x: 160 / 8 of 256's; doubled: 320 / 8 of 512's)
				GSPGPU_FlushDataCache(tex[tex_cur].data, gpu2x ? GBA_H / 8 * (TEX1_SIZE / 8) * 64 * 2
				                                               : GBA_H * 2 / 8 * (TEX_SIZE / 8) * 64 * 2);
				tex_show = tex_cur;
				tex_cur ^= 1; // the GPU may still be drawing the other
				pending = false;
				drawn++;
				win_drawn++;
			}
			ui_frame();
			C3D_FrameBegin(0); // waits only for the GPU's last frame
			ra_frame();
			if (want_top) {
				prep_top();
				C2D_TargetClear(top, C2D_Color32(0, 0, 0, 0xff));
				C2D_SceneBegin(top);
				draw_top();
			}
			if (want_bot) { // a screen not drawn keeps its last picture
				bool toast = ntoasts > 0;
				C2D_TargetClear(bot, COL_BG_BOT);
				C2D_SceneBegin(bot);
				draw_bottom();
				bot_dirty = toast; // once more after the last toast's frame
				bot_secs = secs;
			}
			C3D_FrameEnd(0);
			last_vb = vb;
			redraw = false;
			timing_add(&t_draw, t0);
			continue;
		}

		// Paused (the menu, the achievements): the screens' pace.
		redraw = true; // the game's screens drawn whole again when it goes on
		wait_since = 0;
		ran = false;
		due = 0; // the clock starts again when the game goes on
		win_start = svcGetSystemTick();
		win_frames = win_drawn = 0;
		ui_frame();
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		last_vb = C3D_FrameCounter(0);
		if (close_ach) {
			raview_leave();
			close_ach = false;
		}
		ra_frame(); // badges, a few a frame
		if (mode != M_ACH) prep_top();
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 0xff));
		C2D_SceneBegin(top);
		if (mode == M_ACH) raview_draw_top();
		else draw_top();
		if (menu_active()) menu_dim_top();
		C2D_TargetClear(bot, COL_BG_BOT);
		C2D_SceneBegin(bot);
		if (pop_active()) pop_draw_bottom();
		else if (menu_active()) menu_draw_bottom();
		else if (mode == M_ACH) raview_draw_bottom("");
		else draw_bottom();
		C3D_FrameEnd(0);
	}

	if (audio_on) ndspChnSetPaused(0, true);
	if (save_pending || memcmp(save, save_prev, SAVE_SIZE)) {
		memcpy(save_prev, save, SAVE_SIZE);
		if (!save_write()) snprintf(status, status_size, "Couldn't write the save of %.80s", g->name);
	}
	C3D_FrameSync();
	if (mode == M_ACH || close_ach) raview_leave();
	audio_stop();
	retro_unload_game();
	retro_deinit();
	if (!status[0] && session_unlocks)
		snprintf(status, status_size, "%d achievement%s unlocked in %.80s", session_unlocks, session_unlocks == 1 ? "" : "s", g->name);
	write_log();
	free(lean_heap);
	lean_heap = NULL;
	lean = NULL;
	free(save_prev);
	save_prev = NULL;
	save = NULL;
	textures_free();
	ra_close();
	return !system_quit;

out:
	write_log();
	free(lean_heap);
	lean_heap = NULL;
	lean = NULL;
	free(save_prev);
	save_prev = NULL;
	C3D_FrameSync();
	textures_free();
	ra_close();
	return true;
}
