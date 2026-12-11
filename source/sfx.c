#include "sfx.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RATE      32728                 // the DSP's own output rate: played as made
#define FIRST_CH  1                     // channels 1..3 (0: a GBA game's sound)
#define CHANNELS  3
#define PEAK      3277.0f               // -20 dBFS

// One or two notes a sound: a sine sweeping f0 -> f1, or noise through a one-pole low-pass
// whose opening goes lp0 -> lp1 (a soft rustle, or a whoosh); a quick attack, then an
// exponential fade.
typedef struct { float f0, f1; int ms; float amp; float lp0, lp1; } Note;
static const Note defs[SFX_COUNT][2] = {
	[SFX_MOVE]  = {{1320, 1320, 28, 0.85f, 0, 0}},
	[SFX_SHELF] = {{990, 1320, 45, 0.85f, 0, 0}},
	[SFX_OK]    = {{784, 784, 40, 1.0f, 0, 0}, {1175, 1175, 75, 1.0f, 0, 0}},
	[SFX_BACK]  = {{988, 988, 40, 0.9f, 0, 0}, {659, 659, 75, 0.9f, 0, 0}},
	[SFX_OPEN]  = {{523, 784, 70, 0.9f, 0, 0}},
	[SFX_PAGE]  = {{0, 0, 70, 0.8f, 0.12f, 0.12f}},
	[SFX_FLIP]  = {{0, 0, 140, 0.7f, 0.04f, 0.35f}},
};

static bool on;
static s16 *pcm;                        // every sound, one after another
static u32 start[SFX_COUNT], len[SFX_COUNT];
static ndspWaveBuf wb[CHANNELS];
static int next;

static u32 note_len(const Note *n) { return n->ms ? (u32)n->ms * RATE / 1000 : 0; }

static void render(const Note *n, s16 *out)
{
	u32 count = note_len(n), attack = RATE * 3 / 1000;
	float phase = 0, y = 0;
	u32 seed = 0x9E3779B9u;
	for (u32 i = 0; i < count; i++) {
		float t = (float)i / count;
		float env = i < attack ? (float)i / attack : expf(-4.5f * (float)(i - attack) / (count - attack));
		float v;
		if (n->f0 > 0) {
			float f = n->f0 + (n->f1 - n->f0) * t;
			phase += 2 * (float)M_PI * f / RATE;
			v = sinf(phase);
		} else {
			seed = seed * 1664525u + 1013904223u;
			float x = (float)(int32_t)seed / 2147483648.0f;
			y += (n->lp0 + (n->lp1 - n->lp0) * t) * (x - y);
			v = y * 2.5f;
			if (v > 1) v = 1;
			if (v < -1) v = -1;
		}
		out[i] = (s16)(v * env * n->amp * PEAK);
	}
}

void sfx_init(void)
{
	if (R_FAILED(ndspInit())) return; // no DSP firmware: silent
	u32 total = 0;
	for (int s = 0; s < SFX_COUNT; s++) {
		start[s] = total;
		len[s] = note_len(&defs[s][0]) + note_len(&defs[s][1]);
		total += len[s];
	}
	pcm = linearAlloc(total * sizeof(s16));
	if (!pcm) {
		ndspExit();
		return;
	}
	for (int s = 0; s < SFX_COUNT; s++) {
		render(&defs[s][0], pcm + start[s]);
		if (defs[s][1].ms) render(&defs[s][1], pcm + start[s] + note_len(&defs[s][0]));
	}
	DSP_FlushDataCache(pcm, total * sizeof(s16));
	ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	float mix[12] = {1.0f, 1.0f};
	for (int c = 0; c < CHANNELS; c++) {
		int ch = FIRST_CH + c;
		ndspChnReset(ch);
		ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
		ndspChnSetRate(ch, RATE);
		ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
		ndspChnSetMix(ch, mix);
	}
	memset(wb, 0, sizeof(wb));
	on = true;
}

void sfx_exit(void)
{
	if (!on) return;
	for (int c = 0; c < CHANNELS; c++) ndspChnReset(FIRST_CH + c);
	ndspExit();
	linearFree(pcm);
	pcm = NULL;
	on = false;
}

void sfx_play(int id)
{
	if (!on || id < 0 || id >= SFX_COUNT || !len[id]) return;
	// the channels in turn, so a quick second sound doesn't cut the first short
	int c = next;
	next = (next + 1) % CHANNELS;
	int ch = FIRST_CH + c;
	ndspChnWaveBufClear(ch);
	memset(&wb[c], 0, sizeof(wb[c]));
	wb[c].data_pcm16 = pcm + start[id];
	wb[c].nsamples = len[id];
	ndspChnWaveBufAdd(ch, &wb[c]);
}

void sfx_keys(u32 down, u32 repeat, int ctx)
{
	if (!on) return;
	bool overlay = ctx & SFX_CTX_OVERLAY;
	if (down & KEY_A) sfx_play(SFX_OK);
	else if (down & KEY_B) sfx_play(SFX_BACK);
	else if (down & KEY_START) sfx_play(overlay ? SFX_BACK : SFX_OPEN);
	else if (down & KEY_SELECT) sfx_play(overlay ? SFX_BACK : SFX_OPEN);
	else if (!overlay && (ctx & SFX_CTX_MANUAL) && (repeat & (KEY_L | KEY_R))) sfx_play(SFX_PAGE);
	else if (!overlay && (ctx & SFX_CTX_BOX) && (down & KEY_R)) sfx_play(SFX_FLIP);
	else if (repeat & (KEY_L | KEY_R)) sfx_play(SFX_SHELF);
	else if (down & KEY_X) sfx_play(SFX_OK);
	else if (down & KEY_Y) sfx_play(SFX_SHELF);
	// (the manual's D-pad pans the page while held: no clicks for that)
	else if ((repeat & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) && !(ctx & SFX_CTX_MANUAL)) sfx_play(SFX_MOVE);
}
