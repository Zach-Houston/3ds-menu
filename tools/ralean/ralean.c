/* tools/ralean: a DS or GBA game's achievement set (tools/ratool's <ROM>.txt) compiled into the
 * compact form the engine loads (ra/lean.c's lean_write(): <ROM>.lean), for devdocs/achievements.md:
 * the ARM7 module for a DS game, the menu itself (source/gba.c) for a GBA game.
 *
 *   ralean <set.txt> <out.lean> [--ds | --gba] [--check FRAMES]
 *
 * rcheevos (ra/rcheevos, v12.5, as SAROO's) parses each achievement; lean_compile() writes the
 * compact form. Left out: an achievement that reads past main RAM (the Data TCM, $1000000, is the
 * ARM9's own: the ARM7 can't see it), and, if the set doesn't fit the module's heap, the largest
 * achievements until it does. For a GBA game (--gba): an achievement reading past RA's GBA map
 * ($58000: IWRAM, EWRAM, the cartridge's save RAM), with the menu's far larger room. The blob is
 * loaded back as the engine will load it. --check runs the compact engine and rcheevos side by side on changing fake RAM and compares every unlock
 * (SAROO's tools/rachk checks the engine itself far more thoroughly).
 * Prints one line: "ok <in set> <compiled> <bytes on the DS> dropped:<id,...> dtcm:<id,...>". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "rc_runtime.h"
#include "lean.h"

#define HEAP_DS     176624      /* the module's heap (ra/dsmod/build.sh prints it) */
#define HEAP_GBA    (1 << 20)   /* the menu's room for a GBA set (source/gba.c, GBA_LEAN_HEAP) */
#define DS_LEAN     2048        /* sizeof(LEAN) on the ARM7, rounded up (pointers are 4 bytes there) */
#define MARGIN      4096
#define MAX_ACH     2048

typedef struct { uint32_t id; char *memaddr; size_t len; } Ach;
static Ach ach[MAX_ACH];
static int nach;

static char *field(char **s)
{
	char *f = *s, *t = strchr(f, '\t');
	if (t) { *t = 0; *s = t + 1; } else *s = f + strlen(f);
	return f;
}

/* Any direct read at or past limit (a read after an AddAddress "I:" is an offset, not an address). */
static uint32_t limit = 0x400000u;      /* the DS's main RAM; the GBA's map ends at $58000 */
static int reads_past_main(const char *m)
{
	int after_ptr = 0;
	const char *c = m;
	while (*c) {
		const char *e = c;
		while (*e && *e != '_' && !(*e == 'S' && e > m && e[-1] != 'x'))
			e++;
		int is_ptr = (e - c > 2 && c[1] == ':' && (c[0] == 'I' || c[0] == 'i'));
		if (!after_ptr) {
			for (const char *p = c; p + 2 < e; p++) {
				if (p[0] != '0' || (p[1] != 'x' && p[1] != 'X'))
					continue;
				const char *h = p + 2;
				if (*h && !strchr("0123456789abcdefABCDEF", *h))
					h++;                            /* the size letter (H, X, W, L, M-T, K, I, J, G, space) */
				uint32_t a = (uint32_t)strtoul(h, NULL, 16);
				if (a >= limit)
					return 1;
			}
		}
		after_ptr = is_ptr;
		c = *e ? e + 1 : e;
	}
	return 0;
}

static void *halloc(void *ud, size_t n) { (void)ud; return malloc(n); }

typedef struct { const uint8_t *p; size_t left; } RD;
static int rd(void *ud, void *buf, uint32_t n)
{
	RD *r = (RD*)ud;
	if (n > r->left) return -1;
	memcpy(buf, r->p, n); r->p += n; r->left -= n;
	return 0;
}
typedef struct { uint8_t *p; size_t n, cap; } WR;
static int wr(void *ud, void *buf, uint32_t n)
{
	WR *w = (WR*)ud;
	if (w->n + n > w->cap) { w->cap = (w->n + n) * 2; w->p = realloc(w->p, w->cap); }
	memcpy(w->p + w->n, buf, n); w->n += n;
	return 0;
}
static size_t load_bytes;
static void *count_alloc(void *ud, size_t n) { (void)ud; load_bytes += (n + 3) & ~3u; return malloc(n); }

/* the fake RAM for --check: 4 MB, a few bytes changed each frame */
static uint8_t ram[0x400000];
static uint32_t peek(uint32_t a, uint32_t n, void *ud)
{
	(void)ud;
	if (a >= limit || n > limit - a) return 0;
	uint32_t v = 0;
	for (uint32_t i = 0; i < n; i++) v |= (uint32_t)ram[a + i] << (8 * i);
	return v;
}
static uint32_t rc_hits[MAX_ACH], lean_hits[MAX_ACH], nrc, nlean;
static void rc_ev(const rc_runtime_event_t *e) { if (e->type == RC_RUNTIME_EVENT_ACHIEVEMENT_TRIGGERED && nrc < MAX_ACH) rc_hits[nrc++] = e->id; }
static void lean_ev(void *ud, uint32_t id, int ev) { (void)ud; if (ev == LEAN_EV_TRIGGERED && nlean < MAX_ACH) lean_hits[nlean++] = id; }

static int by_len(const void *a, const void *b)
{
	const Ach *x = a, *y = b;
	return (x->len > y->len) - (x->len < y->len);
}

int main(int argc, char **argv)
{
	if (argc < 3) { fprintf(stderr, "usage: ralean <set.txt> <out.lean> [--ds | --gba] [--check FRAMES]\n"); return 2; }
	int check = 0;
	size_t heap = HEAP_DS;
	for (int i = 3; i < argc; i++) {
		if (strcmp(argv[i], "--gba") == 0) { limit = 0x58000u; heap = HEAP_GBA; }
		else if (strcmp(argv[i], "--ds") == 0) { limit = 0x400000u; heap = HEAP_DS; }
		else if (strcmp(argv[i], "--check") == 0 && i + 1 < argc) check = atoi(argv[++i]);
		else { fprintf(stderr, "ralean: unknown option %s\n", argv[i]); return 2; }
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 1; }
	static char line[1 << 20];
	char dtcm[4096] = "", dropped[4096] = "";
	int total = 0;
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (strncmp(line, "ach\t", 4)) continue;
		char *s = line + 4;
		uint32_t id = (uint32_t)strtoul(field(&s), NULL, 10);
		for (int k = 0; k < 5; k++) field(&s);      /* points, type, badge, title, description */
		char *m = field(&s);
		total++;
		if (reads_past_main(m)) {
			snprintf(dtcm + strlen(dtcm), sizeof(dtcm) - strlen(dtcm), "%s%u", *dtcm ? "," : "", id);
			continue;
		}
		if (nach < MAX_ACH) { ach[nach].id = id; ach[nach].memaddr = strdup(m); ach[nach].len = strlen(m); nach++; }
	}
	fclose(f);
	/* smallest first, so the largest are the last activated and the first dropped */
	qsort(ach, nach, sizeof(Ach), by_len);

	static char scratch[8 << 20];
	rc_runtime_t rt;
	LEAN *L = NULL;
	WR blob = {0};
	int n = nach;
	for (;;) {
		rc_runtime_init(&rt);
		int ok = 0;
		for (int i = 0; i < n; i++)
			if (rc_runtime_activate_achievement(&rt, ach[i].id, ach[i].memaddr, NULL, 0) == RC_OK) ok++;
			else snprintf(dropped + strlen(dropped), sizeof(dropped) - strlen(dropped), "%s%u(parse)", *dropped ? "," : "", ach[i].id);
		if (ok == 0) { printf("none %d 0 0 dropped:%s dtcm:%s\n", total, dropped, dtcm); return 3; }
		int r = lean_compile(&rt, halloc, NULL, scratch, sizeof(scratch), &L);
		/* more of something than the compact form holds (LEAN_E_TOO_BIG, LEAN_E_SCRATCH): far
		 * past the DS's room anyway, so it's trimmed as below */
		int over = (r == LEAN_E_TOO_BIG || r == LEAN_E_SCRATCH) && n > 1;
		if (r != LEAN_OK && !over) { printf("error %d compile %d\n", total, r); return 4; }
		blob.n = 0;
		if (over) goto trim;
		if (lean_write(L, wr, &blob) != LEAN_OK) { printf("error write\n"); return 4; }
		/* loaded back as the module loads it: its bytes, less the PC's own LEAN */
		LEAN *L2 = NULL;
		RD in = { blob.p, blob.n };
		load_bytes = 0;
		r = lean_load(rd, &in, count_alloc, NULL, &L2);
		if (r != LEAN_OK) { printf("error %d load %d\n", total, r); return 4; }
		size_t ds = load_bytes + DS_LEAN;    /* an upper bound: the PC's own LEAN is in load_bytes too */
		if (ds + MARGIN <= heap || n <= 1) {
			if (ds + MARGIN > heap) { printf("toobig %d %d %zu\n", total, n, ds); return 5; }
			FILE *o = fopen(argv[2], "wb");
			if (!o || fwrite(blob.p, 1, blob.n, o) != blob.n) { perror(argv[2]); return 1; }
			fclose(o);
			if (check) {
				/* both engines on the same RAM; the rcheevos runtime as compiled */
				uint32_t seed = 12345;
				for (int fr = 0; fr < check; fr++) {
					for (int k = 0; k < 64; k++) {
						seed = seed * 1103515245u + 12345u;
						uint32_t a = (seed >> 8) % ((k & 1) ? 0x200u : limit);   /* half near the bottom, where tests point */
						seed = seed * 1103515245u + 12345u;
						ram[a] = (uint8_t)(seed >> 16);
					}
					rc_runtime_do_frame(&rt, rc_ev, peek, NULL, NULL);
					lean_do_frame(L2, peek, NULL, lean_ev, NULL);
				}
				int same = (nrc == nlean);
				for (uint32_t k = 0; same && k < nrc; k++) same = (rc_hits[k] == lean_hits[k]);
				fprintf(stderr, "check: %d frames, rcheevos %u unlocks, compact %u: %s\n", check, nrc, nlean, same ? "same" : "DIFFERENT");
				if (!same) return 6;
			}
			printf("ok %d %d %zu dropped:%s dtcm:%s\n", total, n, ds, dropped, dtcm);
			return 0;
		}
		/* too big: the largest fiftieth goes */
	trim:;
		int k = (n + 49) / 50;
		while (k-- && n > 1) {
			n--;
			snprintf(dropped + strlen(dropped), sizeof(dropped) - strlen(dropped), "%s%u", *dropped ? "," : "", ach[n].id);
		}
		rc_runtime_destroy(&rt);
	}
}
