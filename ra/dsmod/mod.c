// The achievements module (ractl.h, devdocs/achievements.md): SAROO's compact engine (ra/lean.c,
// a port of rcheevos's evaluation, checked against rcheevos there) on the DS's ARM7, reading the
// game's main RAM directly every VBlank.
#include <string.h>
#include "ractl.h"
#include "lean.h"

#ifdef RA_HOST                           // tools/ralean/hosttest.c builds this file on the PC
extern volatile uint16_t host_vcount;
extern uint8_t host_ram[];
#define REG_VCOUNT  host_vcount
#define MAIN_RAM    ((uintptr_t)host_ram)
#else
#define REG_VCOUNT  (*(volatile uint16_t*)0x04000006)
#define MAIN_RAM    0x02000000u
#endif
#define MAIN_SIZE   0x00400000u          // RA's DS map: $0000000-$03FFFFF is main RAM
#define LINES       263                  // scanlines a frame

#ifdef RA_HOST
extern char host_heap[];
#define HEAP_START host_heap
#define HEAP_END   (host_heap + 200000)
#else
extern char __end[], __heap_end[];
#define HEAP_START __end
#define HEAP_END   __heap_end
#endif

static RaCtl *ctl;
static LEAN *L;
static uint8_t *heap;
static uint32_t limit, slow;

static void *bump(void *ud, size_t n)
{
	(void)ud;
	n = (n + 7) & ~(size_t)7;            // 8: the PC test's pointers; the ARM7 needs 4
	if (heap + n > (uint8_t*)HEAP_END)
		return NULL;
	void *p = heap;
	heap += n;
	return p;
}

// RA's DS addresses: main RAM; the Data TCM ($1000000) is the ARM9's own and the ARM7 can't see it
// (tools/ralean leaves out achievements that read it). The game's ARM9 may still hold a value it
// just wrote in its data cache (4 KB, write-back): we see it once the line is written back.
static uint32_t peek(uint32_t a, uint32_t n, void *ud)
{
	(void)ud;
	if (a >= MAIN_SIZE || n > MAIN_SIZE - a)
		return 0;
	const volatile uint8_t *p = (const volatile uint8_t*)(MAIN_RAM + a);
	switch (n) {
	case 1: return p[0];
	case 2: return (a & 1) ? (uint32_t)(p[0] | p[1] << 8) : *(const volatile uint16_t*)p;
	case 4:
		if ((a & 3) == 0)
			return *(const volatile uint32_t*)p;
		return p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
	default: {                             // 3 (24-bit)
		uint32_t v = 0;
		for (uint32_t i = 0; i < n && i < 4; i++)
			v |= (uint32_t)p[i] << (8 * i);
		return v;
	}
	}
}

static void unlocked(void *ud, uint32_t id, int event)
{
	(void)ud;
	RaOut *o = &ctl->out;
	if (event != LEAN_EV_TRIGGERED)
		return;
	if (o->nunlocks < sizeof(o->unlock) / sizeof(o->unlock[0])) {
		o->unlock[o->nunlocks].id = id;
		o->unlock[o->nunlocks].frame = o->frames;
	}
	o->nunlocks++;
	ctl->dirty = 1;
}

int ra_init(RaCtl *c, const RaFileHdr *h, ra_read_t read, void *ud)
{
	ctl = c;
	memset(c, 0, sizeof(*c));
	RaOut *o = &c->out;
	o->magic = RA_OUT_MAGIC;
	o->version = RA_VERSION;
	o->state = RA_ST_LOADING;
	c->out_off = h->out_off;
	limit = h->limit_lines ? h->limit_lines : 60;
	heap = (uint8_t*)(((uintptr_t)HEAP_START + 7) & ~(uintptr_t)7);
	o->heap_size = (uint32_t)((uint8_t*)HEAP_END - heap);
	int r = lean_load(read, ud, bump, NULL, &L);
	if (r != LEAN_OK) {
		o->state = RA_ST_LOAD_FAILED;
		o->err = (uint32_t)r;
		L = NULL;
		return r;
	}
	o->heap_used = o->heap_size - (uint32_t)((uint8_t*)HEAP_END - heap);
	// The already-unlocked ids follow the blob (the reads come in order): never evaluated.
	int count = lean_trigger_count(L);
	uint32_t active = (uint32_t)count, ids[32];
	for (uint32_t done = 0; done < h->nids; ) {
		uint32_t n = h->nids - done > 32 ? 32 : h->nids - done;
		if (read(ud, ids, n * 4) != 0)
			break;
		for (uint32_t k = 0; k < n; k++)
			for (int i = 0; i < count; i++)
				if (lean_trigger_id(L, i) == ids[k] && lean_trigger_state(L, i) != RC_TRIGGER_STATE_INACTIVE) {
					lean_trigger_disable(L, i);
					active--;
					break;
				}
		done += n;
	}
	// The out sector as the file has it: a session the menu hasn't collected yet (the game started
	// again from TWiLight Menu++) keeps its unlocks, and those achievements stay unlocked.
	uint32_t pos = h->ids_off + h->nids * 4;
	while (pos < h->out_off) {
		uint32_t n = h->out_off - pos > sizeof(ids) ? sizeof(ids) : h->out_off - pos;
		if (read(ud, ids, n) != 0)
			break;
		pos += n;
	}
	static RaOut prev;
	if (pos == h->out_off && read(ud, &prev, sizeof(prev)) == 0 && prev.magic == RA_OUT_MAGIC && prev.version == RA_VERSION) {
		uint32_t kept = prev.nunlocks < 56 ? prev.nunlocks : 56;
		for (uint32_t k = 0; k < kept; k++) {
			o->unlock[k] = prev.unlock[k];
			for (int i = 0; i < count; i++)
				if (lean_trigger_id(L, i) == prev.unlock[k].id && lean_trigger_state(L, i) != RC_TRIGGER_STATE_INACTIVE) {
					lean_trigger_disable(L, i);
					active--;
					break;
				}
		}
		o->nunlocks = kept;
		o->writes = prev.writes;
	}
	o->active = active;
	return 0;
}

void ra_frame(void)
{
	RaOut *o = &ctl->out;
	if (L == NULL || o->state > RA_ST_RUNNING)
		return;
	if (o->state == RA_ST_LOADING) {
		o->state = RA_ST_RUNNING;
		ctl->dirty = 1;                    // "it ran", even if nothing unlocks
	}
	uint32_t v0 = REG_VCOUNT;
	lean_do_frame(L, peek, NULL, unlocked, NULL);
	uint32_t lines = (REG_VCOUNT + LINES - v0) % LINES;
	o->frames++;
	o->last_lines = lines;
	if (lines > o->max_lines)
		o->max_lines = lines;
	if (o->sum_frames < (1u << 20)) {
		o->sum_lines += lines;
		o->sum_frames++;
	}
	// Too slow for the game: three frames over the limit in a row and it stops for this session.
	if (lines > limit) {
		if (++slow >= 3) {
			o->state = RA_ST_TOO_SLOW;
			ctl->dirty = 1;
		}
	} else
		slow = 0;
	if ((o->frames % (60 * 60 * 5)) == 0)  // the timings, every 5 minutes
		ctl->dirty = 1;
}
