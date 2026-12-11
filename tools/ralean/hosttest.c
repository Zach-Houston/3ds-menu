/* The ARM7 module's own code (ra/dsmod/mod.c) on the PC: an NDSRA.BIN made as the 3DS menu makes
 * it (header, a stand-in for the module, the blob, the unlocked ids, the out sector) read back in
 * order as nds-bootstrap's loader feeds init(), then frames on fake RAM; prints the out sector.
 *   hosttest <set.lean> <unlocked id>... */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "ractl.h"

volatile uint16_t host_vcount;
uint8_t host_ram[0x400000];
char host_heap[200000];


int ra_init(RaCtl *c, const RaFileHdr *h, ra_read_t read, void *ud);
void ra_frame(void);

static uint8_t *file; static size_t fpos, fsize;
static int rd(void *ud, void *buf, uint32_t n)
{
	(void)ud;
	if (fpos + n > fsize) return -1;
	memcpy(buf, file + fpos, n); fpos += n;
	return 0;
}

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	if (!f) return 1;
	static uint8_t blob[1 << 20];
	size_t bn = fread(blob, 1, sizeof(blob), f);
	fclose(f);
	RaFileHdr h; memset(&h, 0, sizeof(h));
	h.magic = RA_FILE_MAGIC; h.version = RA_VERSION;
	h.mod_off = 512; h.mod_size = 512;
	h.blob_off = 1024; h.blob_size = (uint32_t)bn;
	h.ids_off = h.blob_off + h.blob_size; h.nids = (uint32_t)(argc - 2);
	h.out_off = (h.ids_off + h.nids * 4 + 511) & ~511u;
	fsize = h.out_off + 512;
	file = calloc(1, fsize);
	memcpy(file, &h, 512);
	memcpy(file + h.blob_off, blob, bn);
	for (int i = 2; i < argc; i++) { uint32_t id = (uint32_t)atoi(argv[i]); memcpy(file + h.ids_off + 4 * (i - 2), &id, 4); }
	static RaCtl ctl;
	fpos = h.blob_off;                     /* the loader seeks to the blob, then the reads go in order */
	int r = ra_init(&ctl, &h, rd, NULL);
	printf("init %d: active %u, heap %u of %u, state %u\n", r, ctl.out.active, ctl.out.heap_used, ctl.out.heap_size, ctl.out.state);
	uint32_t seed = 12345;
	for (int fr = 0; fr < 200000; fr++) {
		for (int k = 0; k < 64; k++) {
			seed = seed * 1103515245u + 12345u;
			uint32_t a = (seed >> 8) % ((k & 1) ? 0x200u : sizeof(host_ram));
			seed = seed * 1103515245u + 12345u;
			host_ram[a] = (uint8_t)(seed >> 16);
		}
		host_vcount = 200;
		ra_frame();
		ctl.dirty = 0;
	}
	printf("frames %u, state %u, unlocks %u:", ctl.out.frames, ctl.out.state, ctl.out.nunlocks);
	for (uint32_t i = 0; i < ctl.out.nunlocks && i < 56; i++) printf(" %u@%u", ctl.out.unlock[i].id, ctl.out.unlock[i].frame);
	printf("\n");
	/* the game started again before the menu collected: the out sector as the card engine wrote it */
	memcpy(file + h.out_off, &ctl.out, sizeof(RaOut));
	uint32_t before = ctl.out.nunlocks;
	fpos = h.blob_off;
	r = ra_init(&ctl, &h, rd, NULL);
	printf("again: init %d, active %u, unlocks kept %u of %u\n", r, ctl.out.active, ctl.out.nunlocks, before);
	return 0;
}
