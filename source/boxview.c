#include "boxview.h"
#include "art.h"
#include "manual.h"
#include "ra.h"
#include "ui.h"
#include <ctype.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { STOP_FRONT, STOP_BACK, STOP_INSIDE, STOP_CART, STOPS };
static const char *stop_names[STOPS] = {"Front", "Back", "Inside", "Cart"};

#define BOX_CX 200.0f     // the case's middle on the top screen (the redesign's D6: the whole screen is the case's)
#define FLOOR_Y 200.0f    // where it stands
#define CASE_H 150.0f     // a closed case's height
#define DEPTH 0.11f       // a DS case's depth / width
#define CASE_RIM 0.03f    // the plastic border around the insert, of the case's height
#define PERSPECTIVE 600.0f
#define TURN 0.45f        // the Front stop shows the spine: the case turned this far (radians)
#define STRIPS 20         // a face is drawn as this many vertical strips (citro2d draws rectangles)
#define ARRIVE_FRAMES 14
#define FADE_FRAMES 8

// Touchscreen (the redesign's D6): the stops as a row of segments, what's in the box, the prompts
#define SEG_X 14
#define SEG_Y 10
#define SEG_W 73
#define SEG_H 22

// A GBA game's cartridge (the GBA section below): its turn at the Cart stop, its two photos.
#define GBA_CART_TURN 0.35f   // the Cart stop shows it turned this far, its edge to the right
typedef struct { C3D_Tex tex; Tex3DS_SubTexture sub; C2D_Image img; bool ok, tried; } Shell;
static Shell shells[2]; // the cartridge's front (its label a window) and back: box/gba_cart.tex, gba_back.tex
static void shell_load(Shell *s, const char *path);

static Game *game;
static int idx;        // the game's index in the full list (art keys)
static int stop;
static float phi, vel, phi_to; // the case's turn about its upright axis
static int arrive;     // 0..ARRIVE_FRAMES coming out of the carousel, back down when closing
static bool closing;
static int fade;       // 0..FADE_FRAMES since the stop last changed between closed and open
static char title[128];

void box_enter(void)
{
	int sel = carousel_sel();
	game = carousel_count() ? carousel_game(sel) : NULL;
	idx = game ? carousel_index(sel) : -1;
	stop = STOP_FRONT;
	phi = 0;          // flat, as in the carousel; it turns to show the spine as it arrives
	vel = 0;
	phi_to = -TURN;
	arrive = 0;
	closing = false;
	fade = FADE_FRAMES;
	// "LANTERN HOLLOW · BOX"
	size_t n = 0;
	for (const char *p = game ? game->name : ""; *p && n < 90; p++) title[n++] = toupper((u8)*p);
	snprintf(title + n, sizeof(title) - n, "  \xC2\xB7  BOX");
	if (game) games_read_code(game);
	if (game) manual_cover_start(game); // the booklet in the Inside stop
	if (game && game->plat == PLAT_GBA) { // the cartridge's photos (tools/boxtool/gbacart.py), once
		shell_load(&shells[0], MENU_DIR "/box/gba_cart.tex");
		shell_load(&shells[1], MENU_DIR "/box/gba_back.tex");
	}
}

static bool closed_stop(int s) { return s == STOP_FRONT || s == STOP_BACK; }
// What the Circle Pad turns: the closed box, and a GBA game's cartridge (a 3D block too).
static bool turns(int s) { return closed_stop(s) || (s == STOP_CART && game && game->plat == PLAT_GBA); }

// The nearest turn equal to base (mod a full turn) from where it is now.
static float nearest(float base)
{
	float k = roundf((phi - base) / (2 * (float)M_PI));
	return base + k * 2 * (float)M_PI;
}

static void go(int s)
{
	if (s == stop) return;
	if (closed_stop(s) != closed_stop(stop)) fade = 0;
	stop = s;
	if (closed_stop(s)) {
		// the nearest turn that shows this side (front: -TURN, back: pi + TURN)
		phi_to = nearest(s == STOP_FRONT ? -TURN : (float)M_PI + TURN);
	} else if (turns(s)) {
		phi_to = nearest(-GBA_CART_TURN); // the cartridge's front, its edge showing
	}
}

static Chip chips[7];
static int nchips;

static void make_chips(void)
{
	nchips = 0;
	chips[nchips++] = (Chip){"A", "Play", KEY_A, true};
	chips[nchips++] = (Chip){"\xE2\x86\x90\xE2\x86\x92", "View", KEY_RIGHT, false};
	if (game && game->manual) chips[nchips++] = (Chip){"X", "Manual", KEY_X, false};
	if (game && game->zoom) chips[nchips++] = (Chip){"Y", "Zoom", KEY_Y, false};
	chips[nchips++] = (Chip){"R", "Flip", KEY_R, false};
	if (game && game->ra) chips[nchips++] = (Chip){"SELECT", "Achievements", KEY_SELECT, false};
	chips[nchips++] = (Chip){"B", "Back", KEY_B, false};
}

CarouselAction box_update(u32 down, u32 repeat, const touchPosition *touch)
{
	if (closing) {
		if (--arrive <= 0) {
			manual_cover_free(); // not drawn while closing: the GPU is done with it
			return ACT_BACK;
		}
	} else {
		if (arrive < ARRIVE_FRAMES) arrive++;
		make_chips();
		u32 tapped = ui_chips_touch(chips, nchips, down, touch);
		down |= tapped;
		repeat |= tapped;
		if (down & KEY_B || !game) {
			closing = true;
			go(STOP_FRONT);
			phi_to = 0;
		}
		if (game && !closing) {
			if (repeat & KEY_LEFT) go((stop + STOPS - 1) % STOPS);
			if (repeat & KEY_RIGHT) go((stop + 1) % STOPS);
			if (down & KEY_R) {
				if (stop == STOP_CART && turns(stop)) phi_to += (float)M_PI; // the cartridge over
				else go(stop == STOP_FRONT ? STOP_BACK : STOP_FRONT);
			}
			if (down & KEY_A) return ACT_PLAY;
			if ((down & KEY_X) && game->manual) return ACT_MANUAL;
			if ((down & KEY_Y) && game->zoom) return ACT_ZOOM;
			if ((down & KEY_SELECT) && game->ra) return ACT_ACHIEVEMENTS; // the achievements view (raview.h)
			// a tap on a stop's segment: a shortcut for Left/Right
			if ((down & KEY_TOUCH) && touch->py >= SEG_Y && touch->py < SEG_Y + SEG_H && touch->px >= SEG_X &&
			    touch->px < SEG_X + STOPS * SEG_W)
				go((touch->px - SEG_X) / SEG_W);
			// The Circle Pad turns the closed case freely.
			circlePosition cp;
			hidCircleRead(&cp);
			if (turns(stop) && abs(cp.dx) > 20) phi_to += cp.dx / 156.0f * 0.07f;
		}
	}
	vel = vel * 0.62f + (phi_to - phi) * 0.11f; // a spring, settling without a bounce
	phi += vel;
	if (fade < FADE_FRAMES) fade++;
	return ACT_NONE;
}
static float ease(float t) { return t * t * (3 - 2 * t); }

// ---- the closed case ----

typedef struct {
	float ax, az, bx, bz; // the face's left and right edges as you look at it (case space)
	const C2D_Image *img; // NULL: a plain colour
	u32 c1, c2;           // its colours, top and bottom, when plain
	bool label;           // plain front or back: the name on it when it faces you
} Face;

static void project(float x, float z, float cx, float *sx, float *s)
{
	float c = cosf(phi), n = sinf(phi);
	float X = x * c + z * n, Z = -x * n + z * c;
	*s = PERSPECTIVE / (PERSPECTIVE + Z);
	*sx = cx + X * *s;
}

static u32 shade(u32 c, float b)
{
	u8 r = c & 0xff, g = (c >> 8) & 0xff, bl = (c >> 16) & 0xff, a = c >> 24;
	return C2D_Color32((u8)(r * b), (u8)(g * b), (u8)(bl * b), a);
}

static void draw_face(const Face *f, float cx, float cy, float h, float alpha)
{
	// Facing: the face's outward normal against the view (1 = straight at you).
	float dx = f->bx - f->ax, dz = f->bz - f->az, len = sqrtf(dx * dx + dz * dz);
	float nx = dz / len, nz = -dx / len;
	float facing = -(-nx * sinf(phi) + nz * cosf(phi));
	if (facing <= 0) return;
	float bright = 0.45f + 0.55f * facing;
	u8 a = (u8)(alpha * 255);
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, C2D_Color32(0, 0, 0, a), 1 - bright);
	for (int k = 0; k < 4; k++) tint.corners[k].color = (tint.corners[k].color & 0x00ffffff) | (u32)a << 24;

	float minx = 1e9f, maxx = -1e9f;
	for (int i = 0; i < STRIPS; i++) {
		float t0 = (float)i / STRIPS, t1 = (float)(i + 1) / STRIPS;
		float x0, x1, s0, s1;
		project(f->ax + dx * t0, f->az + dz * t0, cx, &x0, &s0);
		project(f->ax + dx * t1, f->az + dz * t1, cx, &x1, &s1);
		if (x1 <= x0) continue;
		float sh = h * (s0 + s1) / 2, y = cy - sh / 2;
		if (x0 < minx) minx = x0;
		if (x1 > maxx) maxx = x1;
		if (f->img) {
			const Tex3DS_SubTexture *src = f->img->subtex;
			Tex3DS_SubTexture sub = *src;
			sub.left = src->left + (src->right - src->left) * t0;
			sub.right = src->left + (src->right - src->left) * t1;
			sub.width = (u16)(x1 - x0 + 1);
			sub.height = (u16)sh;
			C2D_Image strip = {f->img->tex, &sub};
			C2D_DrawParams p = {{x0, y, x1 - x0 + 0.5f, sh}, {0, 0}, 0.5f, 0};
			C2D_DrawImage(strip, &p, &tint);
		} else {
			u32 c1 = shade(f->c1, bright), c2 = shade(f->c2, bright);
			c1 = (c1 & 0x00ffffff) | (u32)a << 24;
			c2 = (c2 & 0x00ffffff) | (u32)a << 24;
			C2D_DrawRectangle(x0, y, 0.5f, x1 - x0 + 0.5f, sh, c1, c1, c2, c2);
		}
	}
	if (f->label && facing > 0.85f && maxx - minx > 60)
		ui_text_fit(game->name, (minx + maxx) / 2, cy + h * 0.25f, 0.5f, C2D_Color32(0xff, 0xff, 0xff, a),
		            C2D_AlignCenter, maxx - minx - 12);
}

static void draw_case(float cx, float bottom, float h, float alpha)
{
	const C2D_Image *front = art_get(ART_FRONT, game, idx);
	const C2D_Image *back = art_get(ART_BACK, game, idx);
	const C2D_Image *spine = art_get(ART_SPINE, game, idx);
	// A DS case is a plastic shell a little bigger than the printed insert under its clear
	// sleeve: the insert wraps round the spine (flush there) and the plastic shows along the top,
	// the bottom and the open edge, where the two halves meet in a seam.
	float m = h * CASE_RIM;                  // the plastic border
	float ih = h - 2 * m;                    // the insert's height
	float iw = ih * cover_aspect(game, front);
	float w = iw + m, d = w * DEPTH, cy = bottom - h / 2;
	u32 c = game->color;
	u32 hue1 = C2D_Color32(0x60 + (c & 0x7f), 0x60 + ((c >> 8) & 0x7f), 0x60 + ((c >> 16) & 0x7f), 0xff);
	u32 hue2 = C2D_Color32(0x10 + ((c >> 8) & 0x3f), 0x10 + ((c >> 16) & 0x3f), 0x20 + ((c >> 24) & 0x3f), 0xff);
	u32 plastic1 = C2D_Color32(0xe4, 0xe7, 0xed, 0xff), plastic2 = C2D_Color32(0xb4, 0xb9, 0xc4, 0xff);
	u32 seam = C2D_Color32(0x5a, 0x60, 0x6c, 0xff);

	// The shadow on the floor, as wide as the case looks.
	float sw = w * (0.55f + 0.45f * fabsf(cosf(phi))) + d;
	for (int i = 0; i < 3; i++)
		C2D_DrawEllipseSolid(cx - sw / 2 - i * 4, bottom - 5 + i, 0.5f, sw + i * 8, 10 - i * 2,
		                     C2D_Color32(0, 0, 0, (u8)(alpha * (60 - i * 15))));

	// Each side: the shell, then what's printed on it (inset), drawn only when it faces you.
	Face shell[4] = {
		{-w / 2, -d / 2, w / 2, -d / 2, NULL, plastic1, plastic2, false}, // front
		{w / 2, d / 2, -w / 2, d / 2, NULL, plastic1, plastic2, false},   // back
		{-w / 2, d / 2, -w / 2, -d / 2, NULL, plastic1, plastic2, false}, // spine (left)
		{w / 2, -d / 2, w / 2, d / 2, NULL, plastic1, plastic2, false},   // the open side
	};
	Face print[4] = {
		{-w / 2, -d / 2, w / 2 - m, -d / 2, front, hue1, hue2, !front},
		{w / 2 - m, d / 2, -w / 2, d / 2, back, C2D_Color32(0x1c, 0x23, 0x35, 0xff),
		 C2D_Color32(0x0e, 0x12, 0x1b, 0xff), !back},
		{-w / 2, d / 2, -w / 2, -d / 2, spine, hue1, hue2, false},
		{w / 2, -d * 0.06f, w / 2, d * 0.06f, NULL, seam, seam, false},   // the seam
	};
	for (int i = 0; i < 4; i++) {
		draw_face(&shell[i], cx, cy, h, alpha);
		draw_face(&print[i], cx, cy, i == 3 ? h : ih, alpha);
	}
}

// ---- open: the inside, the cartridge ----

static void draw_cart(float cx, float bottom, float h, float alpha)
{
	u8 a = (u8)(alpha * 255);
	const C2D_Image *cart = art_get(ART_CART, game, idx);
	C2D_ImageTint tint;
	C2D_AlphaImageTint(&tint, alpha);
	if (cart) {
		float w = h * cart->subtex->width / cart->subtex->height;
		C2D_DrawImageAt(*cart, cx - w / 2, bottom - h, 0.5f, &tint, w / cart->subtex->width, h / cart->subtex->height);
		return;
	}
	// A stand-in: a grey card with the front as its label.
	float w = h * 0.92f, x = cx - w / 2, y = bottom - h;
	ui_round_rect(x, y, w, h, h * 0.06f, C2D_Color32(0x9a, 0xa0, 0xaa, a));
	ui_rect(x + w * 0.1f, y + h * 0.05f, w * 0.8f, h * 0.04f, C2D_Color32(0x7d, 0x83, 0x8e, a));
	float lw = w * 0.8f, lh = h * 0.62f, lx = cx - lw / 2, ly = y + h * 0.14f;
	const C2D_Image *front = art_get(ART_FRONT, game, idx);
	if (front) {
		float fa = cover_aspect(game, front), fh = lh, fw = fh * fa;
		if (fw > lw) { fw = lw; fh = lw / fa; }
		C2D_DrawImageAt(*front, cx - fw / 2, ly + (lh - fh) / 2, 0.5f, &tint, fw / front->subtex->width,
		                fh / front->subtex->height);
	} else {
		ui_rect(lx, ly, lw, lh, C2D_Color32(0xe9, 0xe2, 0xd0, a));
		ui_text_fit(game->name, cx, ly + lh / 2 - 8, 0.4f, C2D_Color32(0x2a, 0x22, 0x30, a), C2D_AlignCenter, lw - 6);
	}
}

static void draw_inside(float cx, float bottom, float alpha)
{
	u8 a = (u8)(alpha * 255);
	const float h = 104;
	float w = h * cover_aspect(game, art_get(ART_FRONT, game, idx)), x = cx - w, y = bottom - h;
	C2D_DrawEllipseSolid(x - 6, bottom - 5, 0.5f, 2 * w + 12, 10, C2D_Color32(0, 0, 0, (u8)(alpha * 70)));
	// the lid's inside, left: the booklet under the clips, its real cover when there's a manual
	ui_rect(x, y, w, h, C2D_Color32(0x2a, 0x2e, 0x38, a));
	const C2D_Image *cover = manual_cover();
	if (cover) {
		float bw = w - 14, bh = h - 14, ca = (float)cover->subtex->width / cover->subtex->height;
		float dw = bw, dh = bw / ca;
		if (dh > bh) {
			dh = bh;
			dw = bh * ca;
		}
		C2D_ImageTint tint;
		C2D_AlphaImageTint(&tint, alpha);
		C2D_DrawImageAt(*cover, x + (w - dw) / 2, y + (h - dh) / 2, 0.5f, &tint, dw / cover->subtex->width,
		                dh / cover->subtex->height);
	} else {
		ui_rect(x + 7, y + 7, w - 14, h - 14, C2D_Color32(0xe9, 0xe2, 0xd0, a));
		ui_text_fit(game->name, x + w / 2, y + 16, 0.42f, C2D_Color32(0x4a, 0x21, 0x60, a), C2D_AlignCenter, w - 24);
		ui_text("Manual", x + w / 2, y + h - 26, 0.38f, C2D_Color32(0x9a, 0x8e, 0x78, a), C2D_AlignCenter);
		for (int i = 0; i < 4; i++)
			ui_rect(x + 16, y + 40 + i * 8, (w - 32) * (i == 3 ? 0.6f : 1), 2, C2D_Color32(0xd6, 0xca, 0xb3, a));
	}
	// the clips at the corners
	u32 clip = C2D_Color32(0xd8, 0xdc, 0xe4, (u8)(alpha * 200));
	ui_rect(x + 3, y + 3, 10, 3, clip);
	ui_rect(x + 3, y + 3, 3, 10, clip);
	ui_rect(x + 3, y + h - 6, 10, 3, clip);
	ui_rect(x + 3, y + h - 13, 3, 10, clip);
	// the hinge
	ui_rect(cx - 2, y, 4, h, C2D_Color32(0x12, 0x14, 0x19, a));
	// the tray, right: the cartridge in its well
	ui_rect(cx + 2, y, w - 2, h, C2D_Color32(0x1a, 0x1c, 0x22, a));
	float ww = w * 0.5f, wh = h * 0.56f, wx = cx + w / 2 - ww / 2, wy = y + h * 0.2f;
	ui_round_rect(wx, wy, ww, wh, 4, C2D_Color32(0x0d, 0x0e, 0x12, a));
	draw_cart(wx + ww / 2, wy + wh - 4, wh - 8, alpha);
}

// ---- a GBA game's box: cardboard, its inside, the cartridge (devdocs/gba.md, "The box") ----

#define GBA_DEPTH 0.17f       // the box's depth / width: thin cardboard
#define GBA_CART_H 112.0f     // the cartridge's height on the top screen
#define GBA_CART_AR (936.0f / 550.0f)  // the photos' frame (tools/boxtool/gbacart.py)
#define GBA_CART_D 0.14f      // 8 mm of 57.5: its depth / width
#define GBA_BODY 0.972f       // below the top part the body is this much of the full width
// the label's window in the front photo, as fractions of the frame (gbacart.py WINDOW)
#define WIN_L (132 / 936.0f)
#define WIN_T (126 / 550.0f)
#define WIN_R (812 / 936.0f)
#define WIN_B (479 / 550.0f)

// A boxtool .tex (RGBA8) into s, once; kept for the menu's life (512 KB for the two).
static void shell_load(Shell *s, const char *path)
{
	if (s->tried) return;
	s->tried = true;
	FILE *f = fopen(path, "rb");
	if (!f) return;
	u8 h[16];
	bool ok = fread(h, 16, 1, f) == 1 && !memcmp(h, "MTX1", 4) && h[12] == 1;
	int tw = h[4] | h[5] << 8, th = h[6] | h[7] << 8, iw = h[8] | h[9] << 8, ih = h[10] | h[11] << 8;
	ok = ok && tw && th && tw <= 512 && th <= 512 && iw && ih && iw <= tw && ih <= th && C3D_TexInit(&s->tex, tw, th, GPU_RGBA8);
	if (ok && fread(s->tex.data, 1, tw * th * 4, f) != (size_t)(tw * th * 4)) {
		C3D_TexDelete(&s->tex);
		ok = false;
	}
	fclose(f);
	if (!ok) return;
	C3D_TexFlush(&s->tex);
	C3D_TexSetFilter(&s->tex, GPU_LINEAR, GPU_LINEAR);
	s->sub = (Tex3DS_SubTexture){(u16)iw, (u16)ih, 0.0f, 1.0f, (float)iw / tw, 1.0f - (float)ih / th};
	s->img = (C2D_Image){&s->tex, &s->sub};
	s->ok = true;
}

static bool is_gba(void) { return game && game->plat == PLAT_GBA; }

static void game_hues(u32 *hue1, u32 *hue2)
{
	u32 c = game->color;
	*hue1 = C2D_Color32(0x60 + (c & 0x7f), 0x60 + ((c >> 8) & 0x7f), 0x60 + ((c >> 16) & 0x7f), 0xff);
	*hue2 = C2D_Color32(0x10 + ((c >> 8) & 0x3f), 0x10 + ((c >> 16) & 0x3f), 0x20 + ((c >> 24) & 0x3f), 0xff);
}

// The cartridge's label: the box front without its silver GAME BOY ADVANCE band, cut to the
// window's shape (from a little below the top, where the title usually is).
static bool label_of(const C2D_Image *front, Tex3DS_SubTexture *out)
{
	if (!front) return false;
	const Tex3DS_SubTexture *s = front->subtex;
	*out = *s;
	float tw = s->right - s->left, th = s->top - s->bottom;   // in texture coordinates
	float want = (WIN_R - WIN_L) * 936.0f / ((WIN_B - WIN_T) * 550.0f);
	float band = 0.15f;
	float vw = s->width * (1 - band), vh = vw / want;
	out->left = s->left + tw * band;
	if (vh <= s->height) {
		float off = (s->height - vh) * 0.3f;
		out->top = s->top - th * off / s->height;
		out->bottom = out->top - th * vh / s->height;
	} else { // a wide picture: its sides go instead
		float cut = (vw - s->height * want) / 2;
		out->left += tw * cut / s->width;
		out->right = s->right - tw * cut / s->width;
	}
	return true;
}

static void draw_box_gba(float cx, float bottom, float h, float alpha)
{
	const C2D_Image *front = art_get(ART_FRONT, game, idx);
	const C2D_Image *back = art_get(ART_BACK, game, idx);
	const C2D_Image *spine = art_get(ART_SPINE, game, idx);
	// Cardboard printed to every edge, no rim; both sides printed with the spine.
	float w = h * cover_aspect(game, front), d = w * GBA_DEPTH, cy = bottom - h / 2;
	u32 hue1, hue2;
	game_hues(&hue1, &hue2);
	float sw = w * (0.55f + 0.45f * fabsf(cosf(phi))) + d;
	for (int i = 0; i < 3; i++)
		C2D_DrawEllipseSolid(cx - sw / 2 - i * 4, bottom - 5 + i, 0.5f, sw + i * 8, 10 - i * 2,
		                     C2D_Color32(0, 0, 0, (u8)(alpha * (60 - i * 15))));
	Face faces[4] = {
		{-w / 2, -d / 2, w / 2, -d / 2, front, hue1, hue2, !front},
		{w / 2, d / 2, -w / 2, d / 2, back, C2D_Color32(0x1c, 0x23, 0x35, 0xff), C2D_Color32(0x0e, 0x12, 0x1b, 0xff), !back},
		{-w / 2, d / 2, -w / 2, -d / 2, spine, hue1, hue2, false},
		{w / 2, -d / 2, w / 2, d / 2, spine, hue1, hue2, false},
	};
	for (int i = 0; i < 4; i++) draw_face(&faces[i], cx, cy, h, alpha);
	if (!front) { // the stand-in's silver band down the left, as on every GBA box
		Face band = {-w / 2, -d / 2, -w / 2 + w * 0.15f, -d / 2, NULL, C2D_Color32(0xe4, 0xe6, 0xea, 0xff),
		             C2D_Color32(0x9a, 0x9e, 0xa6, 0xff), false};
		draw_face(&band, cx, cy, h, alpha);
	}
}

// The cartridge seen straight on, flat (in the insert): the label, then the shell over it.
static void draw_cart_flat(float x, float y, float w, float alpha)
{
	float h = w / GBA_CART_AR;
	C2D_ImageTint tint;
	C2D_AlphaImageTint(&tint, alpha);
	const C2D_Image *media = art_get(ART_CART, game, idx);
	if (media) { // the EmuMovies picture of this game's cartridge
		float mh = w * media->subtex->height / media->subtex->width;
		C2D_DrawImageAt(*media, x, y + (h - mh) / 2, 0.5f, &tint, w / media->subtex->width, mh / media->subtex->height);
		return;
	}
	float lx = x + w * WIN_L, ly = y + h * WIN_T, lw = w * (WIN_R - WIN_L), lh = h * (WIN_B - WIN_T);
	Tex3DS_SubTexture ls;
	const C2D_Image *front = art_get(ART_FRONT, game, idx);
	if (label_of(front, &ls)) {
		C2D_Image li = {front->tex, &ls};
		C2D_DrawParams p = {{lx, ly, lw, lh}, {0, 0}, 0.5f, 0};
		C2D_DrawImage(li, &p, &tint);
	} else {
		u32 hue1, hue2;
		game_hues(&hue1, &hue2);
		u8 a = (u8)(alpha * 255);
		C2D_DrawRectangle(lx, ly, 0.5f, lw, lh, (hue1 & 0xffffff) | (u32)a << 24, (hue1 & 0xffffff) | (u32)a << 24,
		                  (hue2 & 0xffffff) | (u32)a << 24, (hue2 & 0xffffff) | (u32)a << 24);
	}
	if (shells[0].ok) C2D_DrawImageAt(shells[0].img, x, y, 0.5f, &tint, w / shells[0].sub.width, h / shells[0].sub.height);
	else ui_round_rect(x, y, w, h * WIN_T, 3, C2D_Color32(0x50, 0x52, 0x56, (u8)(alpha * 255)));
}

// Open: the booklet on the left, the white cardboard insert on the right with the cartridge in
// its window (as the box's contents come out of its top flap).
static void draw_inside_gba(float cx, float bottom, float alpha)
{
	u8 a = (u8)(alpha * 255);
	C2D_DrawEllipseSolid(cx - 124, bottom - 5, 0.5f, 248, 10, C2D_Color32(0, 0, 0, (u8)(alpha * 70)));
	// the insert
	float iw = 112, ih = 128, ix = cx + 2, iy = bottom - ih;
	C2D_DrawRectangle(ix, iy, 0.5f, iw, ih, C2D_Color32(0xf4, 0xf4, 0xf2, a), C2D_Color32(0xf4, 0xf4, 0xf2, a),
	                  C2D_Color32(0xd8, 0xd8, 0xd3, a), C2D_Color32(0xd8, 0xd8, 0xd3, a));
	float ww = iw - 20, wh = (ww - 10) / GBA_CART_AR + 12, wx = ix + 10, wy = iy + 8;
	ui_rect(wx, wy, ww, wh, C2D_Color32(0xc4, 0xc4, 0xbf, a));
	ui_rect(wx, wy, ww, 2, C2D_Color32(0xa8, 0xa8, 0xa3, a));
	draw_cart_flat(wx + 5, wy + 6, ww - 10, alpha);
	ui_rect(ix, wy + wh + 8, iw, 1, C2D_Color32(0xc8, 0xc8, 0xc3, a));
	// the booklet, a little tilted back
	float bw = 116, bh = 112, bx = cx - bw - 6, by = bottom - bh;
	const C2D_Image *cover = manual_cover();
	C2D_ImageTint tint;
	C2D_AlphaImageTint(&tint, alpha);
	ui_rect(bx + 3, by + 3, bw, bh, C2D_Color32(0, 0, 0, (u8)(alpha * 90)));
	if (cover) {
		float ca = (float)cover->subtex->width / cover->subtex->height, dw = bw, dh = bw / ca;
		if (dh > bh) {
			dh = bh;
			dw = bh * ca;
		}
		C2D_DrawImageAt(*cover, bx + (bw - dw) / 2, by + (bh - dh), 0.5f, &tint, dw / cover->subtex->width, dh / cover->subtex->height);
	} else {
		u32 hue1, hue2;
		game_hues(&hue1, &hue2);
		hue1 = (hue1 & 0xffffff) | (u32)a << 24;
		hue2 = (hue2 & 0xffffff) | (u32)a << 24;
		C2D_DrawRectangle(bx, by, 0.5f, bw, bh, hue1, hue1, hue2, hue2);
		u32 s1 = C2D_Color32(0x9a, 0x9e, 0xa6, a), s2 = C2D_Color32(0xe9, 0xeb, 0xee, a);
		C2D_DrawRectangle(bx, by, 0.5f, bw * 0.14f, bh, s1, s2, s1, s2);
		ui_text_fit(game->name, bx + bw * 0.57f, by + bh * 0.42f, 0.42f, C2D_Color32(0xff, 0xff, 0xff, a), C2D_AlignCenter, bw * 0.78f);
		ui_text("INSTRUCTION BOOKLET", bx + bw * 0.2f, by + bh - 14, 0.28f, C2D_Color32(0xff, 0xff, 0xff, a), C2D_AlignLeft);
	}
}

// The cartridge as a thin block that turns like the box: the front (the label behind the
// shell's window, or the EmuMovies picture), the back photo, grey edges.
static void draw_cart_gba(float cx, float bottom, float h, float alpha)
{
	float w = h * GBA_CART_AR, d = w * GBA_CART_D, cy = bottom - h / 2, bw = w * GBA_BODY;
	u32 g1 = C2D_Color32(0x56, 0x58, 0x5b, 0xff), g2 = C2D_Color32(0x3e, 0x40, 0x43, 0xff);
	float sw = w * (0.4f + 0.6f * fabsf(cosf(phi))) + d;
	for (int i = 0; i < 3; i++)
		C2D_DrawEllipseSolid(cx - sw / 2 - i * 4, bottom - 4 + i, 0.5f, sw + i * 8, 8 - i * 2,
		                     C2D_Color32(0, 0, 0, (u8)(alpha * (60 - i * 15))));
	// The front's height: EmuMovies' picture (1000 x 574) is a little flatter than the photos'
	// frame; the sides and the back follow it, so nothing stands above the front.
	const C2D_Image *media = art_get(ART_CART, game, idx);
	float fh = media ? w * media->subtex->height / media->subtex->width : h, top = bottom - fh;
	// The sides as on a real cartridge: the top part (to 23% down) full width, below its
	// rounded corners; the body below it a little narrower.
	float ut = top + fh * 0.05f, ub = top + fh * 0.23f, lb = bottom - fh * 0.01f;
	Face edges[4] = {
		{-w / 2 * 0.99f, d / 2, -w / 2 * 0.99f, -d / 2, NULL, g1, g2, false},
		{w / 2 * 0.99f, -d / 2, w / 2 * 0.99f, d / 2, NULL, g1, g2, false},
		{-bw / 2, d / 2, -bw / 2, -d / 2, NULL, g1, g2, false},
		{bw / 2, -d / 2, bw / 2, d / 2, NULL, g1, g2, false},
	};
	for (int i = 0; i < 2; i++) draw_face(&edges[i], cx, (ut + ub) / 2, ub - ut, alpha);
	for (int i = 2; i < 4; i++) draw_face(&edges[i], cx, (ub + lb) / 2, lb - ub, alpha);
	Face back = {w / 2, d / 2, -w / 2, d / 2, shells[1].ok ? &shells[1].img : NULL, g1, g2, false};
	draw_face(&back, cx, bottom - fh / 2, fh, alpha);
	if (media) { // EmuMovies' straight-on picture of this game's cartridge, with its real label
		Face f = {-w / 2, -d / 2, w / 2, -d / 2, media, g1, g2, false};
		draw_face(&f, cx, bottom - fh / 2, fh, alpha);
		return;
	}
	(void)cy;
	u32 hue1, hue2;
	game_hues(&hue1, &hue2);
	const C2D_Image *front = art_get(ART_FRONT, game, idx);
	Tex3DS_SubTexture ls;
	C2D_Image li;
	bool has_label = label_of(front, &ls);
	if (has_label) li = (C2D_Image){front->tex, &ls};
	Face label = {-w / 2 + w * WIN_L, -d / 2, -w / 2 + w * WIN_R, -d / 2, has_label ? &li : NULL, hue1, hue2, !has_label};
	draw_face(&label, cx, cy - h / 2 + h * (WIN_T + WIN_B) / 2, h * (WIN_B - WIN_T), alpha);
	Face shell = {-w / 2, -d / 2, w / 2, -d / 2, shells[0].ok ? &shells[0].img : NULL, g1, g2, false};
	if (shells[0].ok) draw_face(&shell, cx, cy, h, alpha);
}

// ---- screens ----

void box_draw_top(void)
{
	// the background: the carousel's, lit behind the case
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, TOP_H, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_OUT);
	for (int i = 0; i < 6; i++)
		C2D_DrawEllipseSolid(BOX_CX - 150 + i * 22, 30 + i * 14, 0.5f, 300 - i * 44, 190 - i * 28,
		                     C2D_Color32(0x2a, 0x35, 0x50, 40));
	if (!game) return;

	art_want_kind(ART_FRONT, game, idx);
	art_want_kind(ART_BACK, game, idx);
	art_want_kind(ART_SPINE, game, idx);
	art_want_kind(ART_CART, game, idx);

	// Coming out: from where the carousel's chosen box stands to the case's place.
	float t = ease((float)arrive / ARRIVE_FRAMES);
	float cx = 200 + (BOX_CX - 200) * t, bottom = 172 + (FLOOR_Y - 172) * t, h = 124 + (CASE_H - 124) * t;
	float f = closing ? 1.0f : ease((float)fade / FADE_FRAMES);
	bool gba = is_gba();
	if (closed_stop(stop) || closing) {
		float a = closing || !closed_stop(stop) ? 1.0f : 0.35f + 0.65f * f;
		if (gba) draw_box_gba(cx, bottom, h, a);
		else draw_case(cx, bottom, h, a);
	} else if (stop == STOP_INSIDE) {
		if (gba) draw_inside_gba(cx, bottom, f * t); // the booklet, the insert with the cartridge
		else draw_inside(cx, bottom, f * t);         // the open case, its hinge in the middle
	} else {
		if (gba) draw_cart_gba(cx, bottom - 10, GBA_CART_H, f * t);
		else draw_cart(cx, bottom - 6, 140, f * t);
	}

	u8 la = (u8)(255 * t);
	float status_x = ui_status(TOP_W - 12, 8, 0.42f, C2D_Color32(0x9f, 0xb0, 0xd0, la), true);
	ui_text_fit(title, 12, 8, 0.42f, C2D_Color32(0x9f, 0xb0, 0xd0, la), C2D_AlignLeft, status_x - 12 - 12);

	// the stops under the case, the one shown in the accent
	static const char *lower[STOPS] = {"front", "back", "inside", "cart"};
	float w[STOPS], total = 0, gap = 22;
	for (int s = 0; s < STOPS; s++) {
		w[s] = ui_text_width(s == stop ? stop_names[s] : lower[s], 0.42f);
		total += w[s] + (s ? gap : 0);
	}
	float x = TOP_W / 2 - total / 2;
	for (int s = 0; s < STOPS; s++) {
		char up[16];
		size_t n = 0;
		for (const char *p = stop_names[s]; *p && n < sizeof(up) - 1; p++) up[n++] = toupper((u8)*p);
		up[n] = 0;
		ui_text(s == stop ? up : lower[s], x, 216, 0.42f,
		        s == stop ? C2D_Color32(0xf0, 0xa0, 0x4b, la) : C2D_Color32(0x85, 0x94, 0xb3, la), C2D_AlignLeft);
		x += w[s] + gap;
	}
}

// One thing that's in the box (or isn't): a dot, lit when it's there.
static void item(float x, float y, const char *name, bool there)
{
	C2D_DrawCircleSolid(x + 3.5f, y + 6, 0.5f, 3.5f, there ? COL_ACCENT : C2D_Color32(0x3a, 0x45, 0x66, 0xff));
	ui_text(name, x + 13, y, 0.42f, there ? COL_TEXT : C2D_Color32(0x5d, 0x6a, 0x88, 0xff), C2D_AlignLeft);
}

void box_draw_bottom(const char *status)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	// the stops: a reminder of Left/Right, and a shortcut
	for (int s = 0; s < STOPS; s++) {
		float x = SEG_X + s * SEG_W;
		bool on = s == stop;
		ui_round_rect(x, SEG_Y, SEG_W - 2, SEG_H, 8, on ? COL_ACCENT : COL_BUTTON_LINE);
		if (!on) ui_round_rect(x + 1, SEG_Y + 1, SEG_W - 4, SEG_H - 2, 7, COL_BUTTON);
		ui_text(stop_names[s], x + (SEG_W - 2) / 2, SEG_Y + 5, 0.42f, on ? COL_ACCENT_INK : COL_TEXT_SOFT, C2D_AlignCenter);
	}
	if (game) {
		ui_text("WHAT'S IN THE BOX", 14, 44, 0.36f, COL_TEXT_FAINT, C2D_AlignLeft);
		item(14, 60, "Box front", art_has(ART_FRONT, game));
		item(14, 78, "Back", art_has(ART_BACK, game));
		item(14, 96, "Spine", art_has(ART_SPINE, game));
		item(160, 60, "Cartridge", art_has(ART_CART, game));
		item(160, 78, "Manual", game->manual);
		item(160, 96, "Zoom pictures", game->zoom);
		if (game->ra) {
			ui_text("ACHIEVEMENTS", 14, 122, 0.36f, COL_TEXT_FAINT, C2D_AlignLeft);
			char v[64];
			if (game->ach_total) snprintf(v, sizeof(v), "%d of %d unlocked", game->ach_got, game->ach_total);
			else snprintf(v, sizeof(v), "%d unlocked", game->ach_got);
			ui_text(v, 14, 138, 0.42f, COL_TEXT, C2D_AlignLeft);
			ui_bar(14, 156, BOT_W - 28, game->ach_got, game->ach_total);
		}
	}
	if (status && *status) ui_text_fit(status, BOT_W / 2, 168, 0.4f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	make_chips();
	ui_chips(chips, nchips);
}
int box_zoom_kind(void)
{
	return stop == STOP_FRONT ? SHEET_FRONT : stop == STOP_BACK ? SHEET_BACK : SHEET_CART;
}
