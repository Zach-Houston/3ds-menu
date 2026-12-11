/*
	Achievements (3ds-menu's fork; its devdocs/achievements.md): the loader's part.

	The 3DS menu writes sd:/NDSRA.BIN (ractl.h) before it starts a DS game. Here, for a DS (not
	DSi-mode) game on the SD card with the DSi's WRAM, the colour LUT off and the usual ARM7 card
	engine: the file must be for this ROM (game code and header CRC); the module is copied to
	RA_BASE in WRAM-B (checked writable first) and its init() loads the set from the file
	behind itself. Then the card engine runs it every VBlank (raActive in its valueBits). Anything
	wrong and the game starts as it would without the file; when the file is this game's, why is
	written into its out sector (RA_ST_REFUSED) so the menu can say so.
*/
#include <string.h>
#include <nds/ndstypes.h>
#include <nds/memory.h>
#include "my_fat.h"
#include "my_sdmmc.h"
#include "tonccpy.h"
#include "debug_file.h"
#include "cardengine_header_arm7.h"
#include "ractl.h"

#define raActiveBit BIT(26)

bool raActive = false;               // raProbe() accepted the file: the WRAM above RA_BASE is taken
u32 dsiWramLimit = 0x80000;          // the WRAM nds-bootstrap may use from 0x03700000 (the ROM's end, its file table)

static aFile raFile;
static RaFileHdr raHdr;
static u32 raPos;
static bool raFileOurs;              // NDSRA.BIN is this game's, this version: its out sector is ours to write
static u32 raRefused;                // why not (RA_REFUSED_*), written by raStart()

// refused: RA_REFUSED_* bits for what rules achievements out (0: nothing does).
void raProbe(const tNDSHeader* ndsHeader, u32 refused) {
	getBootFileCluster(&raFile, "NDSRA.BIN", false);
	if (raFile.firstCluster == CLUSTER_FREE) return;
	fileRead((char*)&raHdr, &raFile, 0, sizeof(raHdr));
	if (raHdr.magic != RA_FILE_MAGIC || raHdr.version != RA_VERSION) {
		dbg_printf("NDSRA.BIN: not a version this build knows\n");
		return;
	}
	if (memcmp(raHdr.gamecode, ndsHeader->gameCode, 4) != 0 || raHdr.header_crc != ndsHeader->headerCRC16) {
		dbg_printf("NDSRA.BIN: for another game\n");   // (left alone: the menu collects it)
		return;
	}
	if (raHdr.mod_size == 0 || raHdr.mod_size > RA_LIMIT - RA_MOD_BASE || (raHdr.out_off & 0x1FF)) return;
	raFileOurs = true;
	if (refused) {
		raRefused = refused;
		dbg_printf("NDSRA.BIN: achievements can't run for this game\n");
		return;
	}
	raActive = true;
	dsiWramLimit = RA_BASE - 0x03700000;
	dbg_printf("NDSRA.BIN: achievements for this game\n");
}

static int raRead(void* ud, void* buf, u32 n) {
	(void)ud;
	fileRead((char*)buf, &raFile, raPos, n);
	raPos += n;
	return 0;
}

// The out sector saying why the module didn't start (the menu shows it at its next start).
static void raRefuse(u32 why) {
	static RaOut o;
	toncset(&o, 0, sizeof(o));
	o.magic = RA_OUT_MAGIC;
	o.version = RA_VERSION;
	o.state = RA_ST_REFUSED;
	o.err = why;
	sdmmc_set_ndma_slot(0);
	fileWrite((char*)&o, &raFile, raHdr.out_off, sizeof(o));
	sdmmc_set_ndma_slot(4);
}

// After everything else is in place, before the game starts.
void raStart(cardengineArm7* ce7) {
	if (!raActive) {
		if (raFileOurs && raRefused) raRefuse(raRefused);
		return;
	}
	RaCtl* ctl = (RaCtl*)RA_BASE;
	vu32* probe = (vu32*)RA_BASE;
	probe[0] = 0x52414D21;
	probe[1] = ~0x52414D21;
	if (probe[0] != 0x52414D21 || probe[1] != ~0x52414D21u) {
		dbg_printf("Achievements: the WRAM isn't the ARM7's\n");
		raRefuse(RA_REFUSED_WRAM_TEST);
		return;
	}
	sdmmc_set_ndma_slot(0);
	fileRead((char*)RA_MOD_BASE, &raFile, raHdr.mod_off, raHdr.mod_size);
	const RaModHdr* mod = (const RaModHdr*)RA_MOD_BASE;
	if (mod->magic != RA_MOD_MAGIC || mod->version != RA_VERSION || mod->end > RA_LIMIT - RA_STACK_SIZE) {
		sdmmc_set_ndma_slot(4);
		dbg_printf("Achievements: not a module\n");
		raRefuse(RA_REFUSED_MODULE);
		return;
	}
	int (*init)(RaCtl*, const RaFileHdr*, ra_read_t, void*) = (void*)mod->init;
	raPos = raHdr.blob_off;
	int r = init(ctl, &raHdr, raRead, NULL);
	if (r != 0) {
		fileWrite((char*)&ctl->out, &raFile, raHdr.out_off, sizeof(RaOut));   // the menu learns why
		sdmmc_set_ndma_slot(4);
		dbg_printf("Achievements: the set didn't load\n");
		return;
	}
	fileWrite((char*)&ctl->out, &raFile, raHdr.out_off, sizeof(RaOut));       // "loaded", for the menu
	sdmmc_set_ndma_slot(4);
	tonccpy(ctl->file, &raFile, sizeof(aFile));
	// the in-game menu's Achievements page (ractl.h RaTitle; 0: an older menu wrote the file)
	ctl->titles_off = raHdr.titles_off;
	ctl->ntitles = raHdr.titles_off ? raHdr.ntitles : 0;
	ctl->nprior = raHdr.nids;
	ctl->frame = mod->frame;
	ctl->magic = RA_CTL_MAGIC;
	ce7->valueBits |= raActiveBit;
	dbg_printf("Achievements: on\n");
}
