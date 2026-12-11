// Achievements on DS games (devdocs/achievements.md): what the 3DS menu, our nds-bootstrap fork
// (ra/ndsb) and the ARM7 module (ra/dsmod) agree on. Little-endian, 32-bit on every side.
//
// The 3DS menu writes sd:/NDSRA.BIN before it starts a DS game: an RaFileHdr, the module
// (ndsra.mod), the game's compiled set (tools/ralean's .lean blob), the ids already unlocked,
// then the out sector. nds-bootstrap's loader finds the file in the SD card's root, checks it's
// for this ROM, copies the module to RA_MOD_BASE in the DSi's WRAM (free in DS games but for
// nds-bootstrap's cache of the ROM's file table and the end of a ROM kept whole in RAM, both kept below it), and calls
// its init(), which loads the set behind itself. Every VBlank the ARM7 card engine calls the
// module's frame() and, when the module says the out sector changed, writes it back into the
// same file (already its full size: nothing is allocated mid-game). At its next start the menu
// reads the out sector (the unlocks, timings) and deletes the file.
#pragma once
#include <stdint.h>

#define RA_BASE        0x03750000u          // in WRAM-B (0x03740000-0x0377FFFF, the ARM7's in DS games): the top 192 KB
#define RA_LIMIT       0x03780000u          // (WRAM-B's mirror follows). Below RA_BASE: nds-bootstrap's file table cache, capped there
#define RA_MOD_BASE    (RA_BASE + 0x400)   // the module is linked here (dsmod/mod.ld)
#define RA_STACK_SIZE  0x800                // the module's own stack, at the top of its room

#define RA_FILE_MAGIC  0x3141524Eu          // "NRA1": NDSRA.BIN
#define RA_MOD_MAGIC   0x314D4152u          // "RAM1": the module's header
#define RA_CTL_MAGIC   0x31435241u          // "ARC1": RaCtl, once the module loaded its set
#define RA_OUT_MAGIC   0x314F524Eu          // "NRO1": the out sector
#define RA_VERSION     1

// RaOut.state
enum { RA_ST_LOADING, RA_ST_RUNNING, RA_ST_TOO_SLOW, RA_ST_LOAD_FAILED, RA_ST_REFUSED };

// RA_ST_REFUSED: RaOut.err says why nds-bootstrap didn't start the module (bits; the loader
// writes it into the file's out sector when the file is for this game, so the menu can tell)
#define RA_REFUSED_DSI_MODE    0x001        // the game runs in DSi mode
#define RA_REFUSED_CARD_ENGINE 0x002        // it needs another of nds-bootstrap's ARM7 card engines
#define RA_REFUSED_WRAM        0x004        // the DSi's WRAM isn't there or is mirrored
#define RA_REFUSED_LUT         0x008        // the colour LUT is on (it takes the WRAM)
#define RA_REFUSED_FLASHCARD   0x010        // the game or nds-bootstrap on a flashcard
#define RA_REFUSED_WRAM_TEST   0x100        // the WRAM didn't keep a test word
#define RA_REFUSED_MODULE      0x200        // the file's module isn't one this nds-bootstrap knows

typedef int (*ra_read_t)(void *ud, void *buf, uint32_t n);   // 0, or <0 failed

typedef struct {                    // NDSRA.BIN's first 512 bytes
	uint32_t magic, version;
	char gamecode[4];               // the ROM header's 0x0C
	uint16_t header_crc, pad;       // the ROM header's 0x15E
	uint32_t mod_off, mod_size;     // the module (ndsra.mod)
	uint32_t blob_off, blob_size;   // the .lean blob
	uint32_t ids_off, nids;         // the achievements already unlocked (u32 ids): never evaluated
	uint32_t out_off;               // the out sector (512 bytes, at a multiple of 512)
	uint32_t limit_lines;           // three frames longer than this (in scanlines, 63.5 us): stop
	uint32_t launch_time;           // when the menu started the game (Unix time; unlocks: plus frames / 60)
	uint32_t titles_off, ntitles;   // the in-game menu's list: RaTitle each, the set's order (0: none, an older menu)
	uint32_t reserved[17];
	char rom[384];                  // the ROM's name, for the menu (UTF-8, 0-ended)
} RaFileHdr;

typedef struct {                    // the out sector: 512 bytes
	uint32_t magic, version;
	uint32_t state;                 // RA_ST_*
	uint32_t err;                   // RA_ST_LOAD_FAILED: lean_load()'s LEAN_E_*
	uint32_t frames;                // VBlanks the module ran
	uint32_t active;                // achievements it evaluates (the set less the unlocked)
	uint32_t max_lines, last_lines; // its slowest frame, its last (scanlines)
	uint32_t sum_lines, sum_frames; // for the average (sum_frames stops at 2^20)
	uint32_t heap_used, heap_size;  // bytes
	uint32_t writes;                // times the card engine wrote this sector (counted before each)
	uint32_t nunlocks;
	// The card engine's own diagnostics (2026-11-30, the module vanished or hung on hardware):
	uint32_t vblanks;               // VBlanks the card engine saw the module there (its control block intact)
	uint32_t entered;               // 1: written just before it first called frame() (state still LOADING after: it crashed there)
	struct { uint32_t id, frame; } unlock[56];
} RaOut;

#define RA_DRY_VBLANKS 60           // the card engine waits this long (1 s) before the module's first frame(): a heartbeat only

typedef struct {                    // the module's first bytes (dsmod/start.s)
	uint32_t magic, version;
	uint32_t init;                  // int init(RaCtl*, const RaFileHdr*, ra_read_t, void *ud): ARM code
	uint32_t frame;                 // void frame(void): ARM code; switches to the module's stack
	uint32_t bss_start, bss_end;    // zeroed by init()
	uint32_t end;                   // the module's heap starts here
} RaModHdr;

typedef struct {                    // at RA_BASE
	uint32_t magic;                 // RA_CTL_MAGIC once init() succeeded
	uint32_t frame;                 // RaModHdr.frame
	volatile uint32_t dirty;        // the module: out changed; the card engine writes it, then 0
	uint32_t out_off;               // RaFileHdr.out_off
	uint32_t file[8];               // nds-bootstrap's aFile for NDSRA.BIN (24 bytes in its my_fat.h)
	uint32_t titles_off, ntitles;   // RaFileHdr's, for the in-game menu (set by the loader after init())
	uint32_t nprior;                // RaFileHdr.nids: unlocked before this session
	uint32_t pad[1];
	RaOut out;                      // RA_BASE + 0x40
} RaCtl;

// The in-game menu's Achievements page (nds-bootstrap's L+Down+SELECT menu, our fork): the menu
// writes a RaTitle per achievement into NDSRA.BIN; the ARM9 menu asks the ARM7 for a page of
// them ('RACH' in its shared command word, sharedAddr[0] the RaMenuPage's address in main RAM,
// [1] the first, [2] how many), and the ARM7 reads them from the file and marks this session's
// unlocks (the out sector's) as unlocked too.
#define RA_TITLE_UNLOCKED  1                // unlocked before this session (the menu) or in it (the ARM7)
#define RA_TITLE_UNCHECKED 2                // not checked on the DS (tools/ratool's skip lines)
#define RA_MENU_MAGIC      0x31504152u      // "RAP1": a page the ARM7 filled
#define RA_MENU_ROWS       16
#define RA_CMD_PAGE        0x48434152u      // "RACH"

typedef struct {                    // 128 bytes; text in plain ASCII (the menu's 8x8 font), 0-ended
	uint32_t id;
	uint16_t points;
	uint8_t flags, pad;             // RA_TITLE_*
	char title[32];
	char desc[88];
} RaTitle;

typedef struct {
	uint32_t magic;                 // RA_MENU_MAGIC once filled
	uint32_t count;                 // achievements in the set (0: no page: achievements aren't on)
	uint32_t unlocked;              // of them, unlocked (before and in this session)
	uint32_t first, n;              // this page: rows first .. first + n - 1
	uint32_t pad[3];
	RaTitle row[RA_MENU_ROWS];
} RaMenuPage;

#ifdef __cplusplus
static_assert(sizeof(RaFileHdr) == 512, "RaFileHdr");
static_assert(sizeof(RaOut) == 512, "RaOut");
static_assert(sizeof(RaTitle) == 128, "RaTitle");
#else
_Static_assert(sizeof(RaFileHdr) == 512, "RaFileHdr");
_Static_assert(sizeof(RaOut) == 512, "RaOut");
_Static_assert(sizeof(RaCtl) <= 0x400, "RaCtl");
_Static_assert(sizeof(RaTitle) == 128, "RaTitle");
_Static_assert(__builtin_offsetof(RaCtl, out) == 0x40, "RaCtl.out");
#endif
