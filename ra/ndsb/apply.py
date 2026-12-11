#!/usr/bin/env python3
# The achievements changes (devdocs/achievements.md) applied to an nds-bootstrap checkout at
# 3f740a4 (build.sh makes one in ~/src/nds-bootstrap): ra_loader.c and ractl.h added, a few
# lines changed in the loader and the ARM7 card engine. Run again: nothing changes twice.
import os, shutil, sys
NB = os.path.join(os.environ.get("NDSB", os.path.expanduser("~/src/nds-bootstrap")), "retail")
HERE = os.path.dirname(os.path.abspath(__file__))
MENU = os.path.normpath(os.path.join(HERE, '..', '..'))

def edit(path, old, new, count=1):
    p = os.path.join(NB, path)
    s = open(p, encoding='utf-8', errors='surrogateescape').read()
    if new in s:
        return
    n = s.count(old)
    if n != count:
        sys.exit(f'{path}: expected {count} of {old!r}, found {n}')
    s = s.replace(old, new)
    open(p, 'w', encoding='utf-8', errors='surrogateescape').write(s)

shutil.copy(os.path.join(MENU, 'ra/dsmod/ractl.h'), os.path.join(NB, 'common/include/ractl.h'))
shutil.copy(os.path.join(HERE, 'ra_loader.c'), os.path.join(NB, 'bootloaderi/source/arm7/ra_loader.c'))

M = 'bootloaderi/source/arm7/main.arm7.c'
edit(M, 'bool colorLutEnabled = false;',
     'bool colorLutEnabled = false;\n'
     '#include "ractl.h"                 // achievements (ra_loader.c): RA_REFUSED_*\n'
     'extern bool raActive;\n'
     'extern u32 dsiWramLimit;\n'
     'void raProbe(const tNDSHeader* ndsHeader, u32 refused);\n'
     'void raStart(cardengineArm7* ce7);')
# the WRAM nds-bootstrap takes for a ROM's end and its file table: below the module's room
edit(M, 'u32 wramSize = (dsiWramAccess && !dsiWramMirrored) ? (colorLutEnabled ? 0x32800 : 0x80000) : 0;',
        'u32 wramSize = (dsiWramAccess && !dsiWramMirrored) ? (colorLutEnabled ? 0x32800 : dsiWramLimit) : 0;')
edit(M, '	if (size > (colorLutEnabled ? 0x32800 : 0x80000)) return;',
        '	if (size > (colorLutEnabled ? 0x32800 : dsiWramLimit)) return;')
# the probe: a DS game with the usual ARM7 card engine, the DSi's WRAM, no colour LUT, the SD card
edit(M, '''		toncset((u32*)CARDENGINEI_ARM9_CLUT_BUFFERED_LOCATION, 0, CARDENGINEI_ARM9_CLUT_BUFFER_CLEAR_SIZE);
		*(u32*)(COLOR_LUT_BUFFERED_LOCATION-4) = 0;
		toncset((u16*)COLOR_LUT_BUFFERED_LOCATION, 0, 0x10000);

		if (ROMsupportsDsiMode(ndsHeader) && dsiModeConfirmed) {
			ce9Location = *(u32*)CARDENGINEI_ARM9_SDK5_BUFFERED_LOCATION;''',
'''		toncset((u32*)CARDENGINEI_ARM9_CLUT_BUFFERED_LOCATION, 0, CARDENGINEI_ARM9_CLUT_BUFFER_CLEAR_SIZE);
		*(u32*)(COLOR_LUT_BUFFERED_LOCATION-4) = 0;
		toncset((u16*)COLOR_LUT_BUFFERED_LOCATION, 0, 0x10000);

		raProbe(ndsHeader, ((ROMsupportsDsiMode(ndsHeader) && dsiModeConfirmed) ? RA_REFUSED_DSI_MODE : 0)
			| (ce7Location != CARDENGINEI_ARM7_LOCATION ? RA_REFUSED_CARD_ENGINE : 0)
			| ((!dsiWramAccess || dsiWramMirrored) ? RA_REFUSED_WRAM : 0)
			| (colorLutEnabled ? RA_REFUSED_LUT : 0)
			| ((gameOnFlashcard || bootstrapOnFlashcard) ? RA_REFUSED_FLASHCARD : 0));

		if (ROMsupportsDsiMode(ndsHeader) && dsiModeConfirmed) {
			ce9Location = *(u32*)CARDENGINEI_ARM9_SDK5_BUFFERED_LOCATION;''')
# WRAM-B's slots 2-7 (0x03750000-0x0377FFFF, the module's room) stay the ARM7's when the game
# starts: for a DS-mode game the ARM9 loader hands WRAM-B and -C to the ARM9 (its card engine
# reads the ROM data nds-bootstrap keeps there, all below RA_BASE once achievements are on).
# Without this the module vanished from the ARM7 at the game's start (the user's first test:
# loaded, 0 frames, no in-game menu entry).
# WRAM-B's slots 2-7 (0x03750000-0x0377FFFF, the module's room) stay the ARM7's when the game
# starts: for a DS-mode game the ARM9 loader hands WRAM-B and -C to the ARM9 (its card engine
# reads the ROM data nds-bootstrap keeps there, all below RA_BASE once achievements are on).
# Without it the module vanishes from the ARM7 at the game's start. With it (and the module run
# from the first frame) Mario Kart DS hung on a white screen: the diagnostic build (raFrame's
# heartbeat and "entered") is to tell whether this or the module is the cause.
edit(M, '''	arm9_boostVram = boostVram;''', '''	arm9_boostVram = boostVram;
	{
		extern bool arm9_raKeepWramB;
		arm9_raKeepWramB = raActive;
	}''')
A9L = 'bootloaderi/source/arm9/main.arm9.c'
edit(A9L, 'bool arm9_boostVram = false;', 'bool arm9_boostVram = false;\n'
     "bool arm9_raKeepWramB = false; // 3ds-menu's fork: WRAM-B slots 2-7 stay the ARM7's (the achievements module)")
edit(A9L, '''				arm9_SCFG_CLK = REG_SCFG_CLK;
				// transferToArm9(15);
				for (int i = 0; i < 16; i++) {
					transferToArm9(i);
				}''', '''				arm9_SCFG_CLK = REG_SCFG_CLK;
				// transferToArm9(15);
				for (int i = 0; i < 16; i++) {
					// WRAM-B's slots whose place (bits 2-4: 32 KB steps from 0x03740000; the
					// slots go in reverse, slot 0 at the top) is in 0x03750000-0x0377FFFF
					// stay the ARM7's: the achievements module's code, heap and stack
					if (arm9_raKeepWramB && i < 8) {
						const u32 at = 0x03740000 + ((*(vu8*)(REG_MBK_CACHE_START + i) >> 2) & 7) * 0x8000;
						if (at >= 0x03750000 && at < 0x03780000) continue;
					}
					transferToArm9(i);
				}''')

edit(M, '''	toncset16((u32*)IMAGES_LOCATION, 0, (256*192)*3);	// Clear nds-bootstrap images''',
'''	raStart((cardengineArm7*)ce7Location);	// achievements, when raProbe() accepted NDSRA.BIN

	toncset16((u32*)IMAGES_LOCATION, 0, (256*192)*3);	// Clear nds-bootstrap images''')

H = 'bootloaderi/source/arm7/hook_arm9.c'
edit(H, '''		if (fntFatSize <= (colorLutEnabled ? 0x32800 : 0x80000)) {''',
'''		extern u32 dsiWramLimit;
		if (fntFatSize <= (colorLutEnabled ? 0x32800 : dsiWramLimit)) {''')

C = 'cardenginei/arm7/source/cardengine.c'
edit(C, '#define clearRamOnReset BIT(23)',
     '#define clearRamOnReset BIT(23)\n#define raActive BIT(26)')
edit(C, '#include "sr_data_error.h"      // For showing an error screen',
'''#include "sr_data_error.h"      // For showing an error screen
#include "ractl.h"''')
edit(C, 'void myIrqHandlerVBlank(void) {',
'''#if !defined(TWLSDK) && !defined(ALTERNATIVE)
// Achievements (3ds-menu's fork; ractl.h): the module the loader put in WRAM-B, every VBlank, and
// its out sector written back into NDSRA.BIN when it changed, as a save is (or next frame).
static u32 raSeen;     // VBlanks with the module's control block intact
static bool raEntered; // "entered" is on the card: the module may run

static bool raWrite(RaCtl* ctl) {
	if (isSdEjected() || !tryLockMutex(&saveMutex)) return false;
	ctl->dirty = 0;
	ctl->out.writes++;
	sdmmc_set_ndma_slot(4);
	fileWrite((char*)&ctl->out, (aFile*)ctl->file, ctl->out_off, sizeof(RaOut));
	sdmmc_set_ndma_slot(0);
	unlockMutex(&saveMutex);
	return true;
}

// Diagnostic (2026-11-30): for RA_DRY_VBLANKS only a heartbeat into the file (the module's
// memory survived the game's start), then "entered" written before its first frame(), so a hang
// there shows in the file.
static void raFrame(void) {
	RaCtl* ctl = (RaCtl*)RA_BASE;
	if (ctl->magic != RA_CTL_MAGIC) return;
	ctl->out.vblanks = ++raSeen;
	if (raSeen <= RA_DRY_VBLANKS) {
		if (raSeen % 60 == 1) ctl->dirty = 1;
	} else if (!raEntered) {
		ctl->out.entered = 1;
		raEntered = raWrite(ctl); // the module runs only once that's on the card
		return;
	} else {
		((void (*)(void))ctl->frame)();
	}
	if (ctl->dirty) raWrite(ctl);
}
#endif

void myIrqHandlerVBlank(void) {''')
edit(C, '''		(*cheatEngine)();
	}
''', '''		(*cheatEngine)();
	}

	#if !defined(TWLSDK) && !defined(ALTERNATIVE)
	if (valueBits & raActive) {
		raFrame();
	}
	#endif
''')
print('applied')

# the banner's title: the 3DS menu checks it before it relies on the fork (ra.c ra_fork_installed())
edit('Makefile', 'GAME_TITLE     := nds-bootstrap\n', 'GAME_TITLE     := nds-bootstrap + achievements\n')
print('banner')

# ---- the in-game menu's Achievements page (2026-11-30; ractl.h RaTitle, RaMenuPage) ----
# ARM7: a page of the list, read from NDSRA.BIN, this session's unlocks marked
edit(C, '''void myIrqHandlerVBlank(void) {''', '''// Achievements (3ds-menu's fork): a page of the in-game menu's list ('RACH', inGameMenu.c), read
// from NDSRA.BIN as the manual's lines are, this session's unlocks (the out sector's) marked.
void raMenuPage(u32 dst, u32 first, u32 n) {
	if (dst < 0x02000000 || dst >= 0x03000000 || (dst & 3)) return;
	RaMenuPage* p = (RaMenuPage*)dst;
	p->count = 0;
	p->unlocked = 0;
	p->first = first;
	p->n = 0;
	#if !defined(TWLSDK) && !defined(ALTERNATIVE)
	RaCtl* ctl = (RaCtl*)RA_BASE;
	if ((valueBits & raActive) && ctl->magic == RA_CTL_MAGIC && ctl->ntitles) {
		const u32 total = ctl->ntitles;
		const RaOut* o = &ctl->out;
		const u32 fresh = o->nunlocks < 56 ? o->nunlocks : 56;
		p->count = total;
		p->unlocked = ctl->nprior + fresh < total ? ctl->nprior + fresh : total;
		if (first > total) first = total;
		if (n > RA_MENU_ROWS) n = RA_MENU_ROWS;
		if (n > total - first) n = total - first;
		if (n) {
			fileRead((char*)p->row, (aFile*)ctl->file, ctl->titles_off + first * sizeof(RaTitle), n * sizeof(RaTitle));
			for (u32 i = 0; i < n; i++) {
				for (u32 k = 0; k < fresh; k++) {
					if (p->row[i].id == o->unlock[k].id) p->row[i].flags |= RA_TITLE_UNLOCKED;
				}
			}
		}
		p->first = first;
		p->n = n;
	}
	#endif
	p->magic = RA_MENU_MAGIC;
}

void myIrqHandlerVBlank(void) {''')

A7 = 'cardenginei/arm7/source/inGameMenu.c'
edit(A7, 'extern void unloadInGameMenu(void);',
     'extern void unloadInGameMenu(void);\nextern void raMenuPage(u32 dst, u32 first, u32 n); // achievements (3ds-menu\'s fork; ractl.h)')
edit(A7, '''				case 0x574D4152: // RAMW''', '''				case 0x48434152: // RACH: a page of the achievements (3ds-menu's fork; ractl.h)
					raMenuPage(sharedAddr[0], sharedAddr[1], sharedAddr[2]);
					break;
				case 0x574D4152: // RAMW''')

# ARM9: the menu's Achievements entry (when they're on) and its page
H9 = 'cardenginei/arm9_igm/source/inGameMenu.h'
edit(H9, '''	MENU_QUIT = 7
} MenuItem;''', '''	MENU_QUIT = 7,
	MENU_ACHIEVEMENTS = 8 // 3ds-menu's fork: the game's achievements (ractl.h)
} MenuItem;''')
A9 = 'cardenginei/arm9_igm/source/inGameMenu.c'
edit(A9, '#include "tonccpy.h"\n', '#include "tonccpy.h"\n#include "ractl.h"\n')
edit(A9, '''		if(igmText.rtl)
			printRight(0x1D, i, igmText.menu[menuItems[i]], FONT_WHITE, false);
		else
			print(2, i, igmText.menu[menuItems[i]], FONT_WHITE, false);''', '''		const unsigned char *label = menuItems[i] == MENU_ACHIEVEMENTS ? (const unsigned char *)"Achievements" : igmText.menu[menuItems[i]];
		if(igmText.rtl)
			printRight(0x1D, i, label, FONT_WHITE, false);
		else
			print(2, i, label, FONT_WHITE, false);''')
edit(A9, '''static void drawMainMenu(MenuItem *menuItems, int menuItemCount) {''', '''#ifndef B4DS
// Achievements (3ds-menu's fork; ractl.h): the game's list, a page at a time from the ARM7, which
// reads it from NDSRA.BIN and marks this session's unlocks.
static RaMenuPage raPage __attribute__((aligned(32)));

static u32 raRequest(u32 first, u32 n) {
	raPage.magic = 0;
	raPage.count = 0;
	DC_FlushRange(&raPage, sizeof(raPage)); // nothing of ours written over the ARM7's later
	sharedAddr[0] = (u32)&raPage;
	sharedAddr[1] = first;
	sharedAddr[2] = n;
	sharedAddr[4] = RA_CMD_PAGE;
	for (int i = 0; i < 120 && sharedAddr[4] == RA_CMD_PAGE; i++) {
		while (REG_VCOUNT != 191) mySwiDelay(100);
		while (REG_VCOUNT == 191) mySwiDelay(100);
	}
	DC_InvalidateRange(&raPage, sizeof(raPage));
	return raPage.magic == RA_MENU_MAGIC ? raPage.count : 0;
}

static int raDigits(u32 v) {
	int d = 1;
	while (v >= 10) {
		v /= 10;
		d++;
	}
	return d;
}

static void raNumberRight(int xRight, int y, u32 v, FontPalette palette) {
	int d = raDigits(v);
	printDec(xRight - d + 1, y, v, d, palette, false);
}

// The list: 16 to a page, unlocked ones in green with a star, the rest grey (darker: not checked
// on the DS), points at the right; the highlighted one's description below. Up/Down move,
// Left/Right or L/R a page, B back.
static void achievementsMenu(void) {
	u32 count = raRequest(0, RA_MENU_ROWS);
	if (count == 0)
		return;
	u32 sel = 0;
	while (1) {
		u32 top = sel - sel % RA_MENU_ROWS;
		if (raPage.magic != RA_MENU_MAGIC || raPage.first != top)
			raRequest(top, RA_MENU_ROWS);
		clearScreen(false);
		print(1, 0, (const unsigned char *)"Achievements", FONT_LIGHT_BLUE, false);
		raNumberRight(30, 0, count, FONT_LIGHT_BLUE);
		int x = 30 - raDigits(count);
		printChar(x, 0, '/', FONT_LIGHT_BLUE, false);
		raNumberRight(x - 1, 0, raPage.unlocked, FONT_LIME);
		for (u32 i = 0; i < raPage.n && i < RA_MENU_ROWS; i++) {
			const RaTitle *t = &raPage.row[i];
			const bool got = t->flags & RA_TITLE_UNLOCKED;
			const FontPalette palette = got ? FONT_LIME : ((t->flags & RA_TITLE_UNCHECKED) ? FONT_DARKER_GRAY : FONT_LIGHT_GRAY);
			unsigned char name[25];
			int k = 0;
			for (; k < 24 && t->title[k]; k++)
				name[k] = t->title[k];
			name[k] = 0;
			printChar(1, 2 + i, got ? '*' : '-', palette, false);
			print(3, 2 + i, name, palette, false);
			raNumberRight(30, 2 + i, t->points, palette);
		}
		printChar(0, 2 + (sel - top), '>', FONT_WHITE, false);
		if (sel - top < raPage.n) {
			const RaTitle *c = &raPage.row[sel - top];
			unsigned char desc[sizeof(c->desc) + 1];
			int k = 0;
			for (; k < (int)sizeof(c->desc) && c->desc[k]; k++)
				desc[k] = c->desc[k];
			desc[k] = 0;
			printMsg(19, desc, (c->flags & RA_TITLE_UNLOCKED) ? FONT_LIME : FONT_WHITE, false);
		}

		waitKeys(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R | KEY_B);
		if (KEYS & KEY_UP) {
			sel = sel > 0 ? sel - 1 : count - 1;
		} else if (KEYS & KEY_DOWN) {
			sel = sel + 1 < count ? sel + 1 : 0;
		} else if (KEYS & (KEY_LEFT | KEY_L)) {
			sel = sel >= RA_MENU_ROWS ? sel - RA_MENU_ROWS : 0;
		} else if (KEYS & (KEY_RIGHT | KEY_R)) {
			sel = sel + RA_MENU_ROWS < count ? sel + RA_MENU_ROWS : count - 1;
		} else if (KEYS & KEY_B) {
			do {
				while (REG_VCOUNT != 191) mySwiDelay(100);
				while (REG_VCOUNT == 191) mySwiDelay(100);
			} while(KEYS & KEY_B);
			break;
		}
	}
}
#endif

static void drawMainMenu(MenuItem *menuItems, int menuItemCount) {''')
edit(A9, '''	MenuItem menuItems[8];
	int menuItemCount = 0;
	if(!exception)
		menuItems[menuItemCount++] = MENU_EXIT;''', '''	MenuItem menuItems[9];
	int menuItemCount = 0;
	if(!exception)
		menuItems[menuItemCount++] = MENU_EXIT;
	#ifndef B4DS
	if(!exception) {
		// Achievements, when they're on for this game: asked once the ARM7 is in its menu loop
		// (it has replaced 'REDY' with the keys), or it would take the request for an exit
		for (int i = 0; i < 120 && sharedAddr[5] == 0x59444552; i++) {
			while (REG_VCOUNT != 191) mySwiDelay(100);
			while (REG_VCOUNT == 191) mySwiDelay(100);
		}
		if (sharedAddr[5] != 0x59444552 && raRequest(0, 0) > 0)
			menuItems[menuItemCount++] = MENU_ACHIEVEMENTS;
	}
	#endif''')
edit(A9, '''				case MENU_QUIT:
					if (boolQuestion(igmText.quitGameMessage)) {''', '''				#ifndef B4DS
				case MENU_ACHIEVEMENTS:
					achievementsMenu();
					break;
				#endif
				case MENU_QUIT:
					if (boolQuestion(igmText.quitGameMessage)) {''')
print('in-game menu: achievements')
