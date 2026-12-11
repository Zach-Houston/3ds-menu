// Drawing helpers and the theme (colours from the carousel mockups).
#pragma once
#include <citro2d.h>

#define TOP_W 400
#define TOP_H 240
#define BOT_W 320
#define BOT_H 240

#define COL_BG_TOP_IN   C2D_Color32(0x2a, 0x35, 0x50, 0xff)
#define COL_BG_TOP_OUT  C2D_Color32(0x0c, 0x0f, 0x18, 0xff)
#define COL_FLOOR       C2D_Color32(0x05, 0x07, 0x0b, 0xff)
#define COL_BG_BOT      C2D_Color32(0x14, 0x19, 0x25, 0xff)
#define COL_BUTTON      C2D_Color32(0x1c, 0x23, 0x35, 0xff)
#define COL_BUTTON_LINE C2D_Color32(0x2c, 0x35, 0x50, 0xff)
#define COL_FOOTER      C2D_Color32(0x0e, 0x12, 0x1b, 0xff)
#define COL_TEXT        C2D_Color32(0xff, 0xff, 0xff, 0xff)
#define COL_TEXT_SOFT   C2D_Color32(0xc8, 0xd3, 0xea, 0xff)
#define COL_TEXT_DIM    C2D_Color32(0x9f, 0xb0, 0xd0, 0xff)
#define COL_TEXT_FAINT  C2D_Color32(0x85, 0x94, 0xb3, 0xff)
#define COL_ACCENT      C2D_Color32(0xf0, 0xa0, 0x4b, 0xff)
#define COL_ACCENT_INK  C2D_Color32(0x22, 0x14, 0x0a, 0xff)

void ui_init(void);
void ui_exit(void);
void ui_frame(void); // clears the per-frame text buffer
// The clock and the battery (its icon and percentage; green while on the charger, red at 15%
// or less), right-aligned at right on a text line at y of the given size. Returns its left edge.
// with_pct false: the icon without the percentage (a long line beside it).
float ui_status(float right, float y, float size, u32 color, bool with_pct);
float ui_status_width(float size, bool with_pct); // at most

// Text in the system font. flags: C2D_AlignLeft/Center/Right. size: 1.0 = 30 px font.
void ui_text(const char *s, float x, float y, float size, u32 color, u32 flags);
// Same, cut with "..." to fit max_w pixels.
void ui_text_fit(const char *s, float x, float y, float size, u32 color, u32 flags, float max_w);
float ui_text_width(const char *s, float size);
// s broken at spaces into up to max_lines lines no wider than max_w (the last takes the rest:
// draw it with ui_text_fit). Measures, so call it when the text changes, not every frame.
#define UI_WRAP_LEN 160
int ui_wrap(const char *s, float size, float max_w, char (*lines)[UI_WRAP_LEN], int max_lines);

void ui_rect(float x, float y, float w, float h, u32 color);
void ui_round_rect(float x, float y, float w, float h, float r, u32 color);
// A button with a label, highlighted or not, dimmed if disabled.
void ui_button(float x, float y, float w, float h, const char *label, bool primary, bool enabled);

// The button prompts along the bottom of the touchscreen (the redesign's rule: every action has a
// button; a prompt can be tapped, and then does what its button does). y 186 to 240, two rows.
typedef struct {
	const char *key;   // "A", "L/R", "START", "\xE2\x86\x90\xE2\x86\x92" (left/right)...
	const char *label;
	u32 mask;          // the keys a tap stands for (hidKeysDown bits); 0: a reminder only
	bool main;         // the screen's main action, in the accent
} Chip;
#define CHIPS_Y 186
void ui_chips(const Chip *chips, int n);
// One button as the prompts draw it: the system font's symbol for A B X Y L R and the D-pad,
// a pill with the word for START and SELECT (pill_ink: the word's colour, on an ink pill).
float ui_key_width(const char *key);
void ui_key(const char *key, float x, float y, float h, u32 ink, u32 pill_ink);
u32 ui_chips_touch(const Chip *chips, int n, u32 down, const touchPosition *touch); // the tapped prompt's keys
// "Label ........ value" across the touchscreen, the label dim.
void ui_kv(float y, const char *label, const char *value);
// A thin progress bar, done of total in green (ui_bar_color: in that colour).
void ui_bar(float x, float y, float w, int done, int total);
void ui_bar_color(float x, float y, float w, int done, int total, u32 color);
#define COL_GOT    C2D_Color32(0x7c, 0xd6, 0x95, 0xff) // unlocked
#define COL_GOLD   C2D_Color32(0xf2, 0xc1, 0x4e, 0xff) // mastered; points
#define COL_SILVER C2D_Color32(0xc9, 0xd3, 0xe6, 0xff) // beaten

// Achievement points' coin: an original 12x16 pixel-art sprite, drawn pixel by pixel at px
// screen pixels each (1: 12x16). Its width is 12 * px.
#define COIN_W 12
#define COIN_H 16
void ui_coin(float x, float y, float px);
// "<coin> 1,347" right-aligned at x_right (the coin at the text's height); returns its left edge.
float ui_points_right(float x_right, float y, const char *text, float size, u32 color);
// "1,347" with thousands commas.
void ui_number(char *out, size_t size, int n);
