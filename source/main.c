// 3DS menu: entry point and main loop.
#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>
#include "art.h"
#include "boxview.h"
#include "carousel.h"
#include "games.h"
#include "gba.h"
#include "grid.h"
#include "home.h"
#include "launch.h"
#include "library.h"
#include "manual.h"
#include "menu.h"
#include "pictures.h"
#include "pop.h"
#include "profile.h"
#include "ra.h"
#include "raview.h"
#include "sfx.h"
#include "ui.h"
#include "users.h"
#include "userscr.h"

#define SLIDE_FRAMES 16 // carousel <-> grid, as SAROO's

// libctru splits the memory between its two heaps: by default at most 24 MB of ordinary heap and
// the rest linear (for the GPU and the DSP). The menu's textures need far less than that, and a
// GBA game (gba.c) needs room for gpSP's 10.5 MB of code caches and its ROM, so: 20 MB linear,
// the rest (about 40 MB on an Old 3DS) ordinary.
u32 __ctru_linear_heap_size = 20 << 20;

typedef enum { SCR_HOME, SCR_WHO, SCR_CAROUSEL, SCR_GRID, SCR_BOX, SCR_MANUAL, SCR_ACH, SCR_PROFILE } Screen;

static float ease(float t) { return t * t * (3 - 2 * t); }

// The user playing's plays, favourites and unlocks (users.h).
static void start_user(GameList *games)
{
	lib_user(games);
	ra_set_user(users_current());
	ra_index(games);
	carousel_refilter();
	lib_set_str("user", users_get(users_current())->id);
}

int main(void)
{
	gfxInitDefault();
	amInit();
	nsInit();
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	C2D_Prepare();
	C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
	C3D_RenderTarget *bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
	ui_init();
	art_init();
	sfx_init();
	hidSetRepeatParameters(18, 5);

	// First frame while scanning (the game card and a big ROM folder take a moment).
	ui_frame();
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(top, COL_BG_TOP_OUT);
	C2D_SceneBegin(top);
	ui_text("Looking for games...", TOP_W / 2, 110, 0.6f, COL_TEXT_DIM, C2D_AlignCenter);
	C2D_TargetClear(bot, COL_BG_BOT);
	C3D_FrameEnd(0);

	launch_restore();
	lib_state_load();
	users_load();
	int launcher = users_find(lib_get_str("user")); // who started the last game (or was last here)
	if (launcher < 0) launcher = 0;
	bool resume = lib_get("resume", 0);             // the menu was left for a game: back to it
	ra_start(launcher); // the last DS session's unlocks, to whoever started it
	GameList games;
	games_scan(&games);
	art_index(&games);
	manual_index(&games);
	lib_load(&games);
	carousel_init(&games);
	carousel_load();
	home_init(&games);
	profile_init(&games);

	char status[160] = "";
	if (ra_news()) snprintf(status, sizeof(status), "%s", ra_news());
	bool leaving = false;
	Screen scr, box_from = SCR_CAROUSEL, manual_from = SCR_CAROUSEL, ach_from = SCR_CAROUSEL;
	Game *ach_game = NULL; // the game the achievements view shows
	bool close_manual = false; // its textures are freed once the GPU has finished the last frame
	bool close_ach = false;    // the same for the achievements view's badges
	int slide = 0, slide_to = 0; // frames: 0 = the carousel, SLIDE_FRAMES = the grid
	users_set_current(launcher);
	if (resume) {
		start_user(&games);
		home_enter();
		scr = SCR_CAROUSEL;
		if (lib_get("screen", 0) == 1) {
			grid_enter();
			scr = SCR_GRID;
			slide = slide_to = SLIDE_FRAMES;
		}
	} else if (users_on()) {
		userscr_enter(true);
		scr = SCR_WHO;
	} else {
		start_user(&games);
		home_enter();
		scr = SCR_HOME;
	}
	lib_set("resume", 0);
	lib_save_state();

	while (aptMainLoop()) {
		hidScanInput();
		u32 down = hidKeysDown(), repeat = hidKeysDownRepeat();
		touchPosition touch;
		hidTouchRead(&touch);

		if (slide != slide_to) {
			slide += slide < slide_to ? 1 : -1;
		} else if (pop_active()) {
			sfx_keys(down, repeat, SFX_CTX_OVERLAY);
			pop_update(down, repeat, &touch);
			if (scr == SCR_GRID) grid_update(0, 0, &touch); // keeps the rows following the highlight
		} else if (!leaving) {
			CarouselAction act;
			sfx_keys(down, repeat, menu_active() ? SFX_CTX_OVERLAY
			                     : scr == SCR_MANUAL ? SFX_CTX_MANUAL : scr == SCR_BOX ? SFX_CTX_BOX : SFX_CTX_SCREEN);
			if (menu_active()) { // the Options menu (START): its choice is the screen's action
				int a = menu_update(down, repeat, &touch);
				act = a > 0 ? (CarouselAction)a : ACT_NONE;
				if (scr == SCR_GRID) grid_update(0, 0, &touch);
			} else {
				act = scr == SCR_HOME     ? home_update(down, repeat, &touch)
				    : scr == SCR_WHO      ? userscr_update(down, repeat, &touch)
				    : scr == SCR_CAROUSEL ? carousel_update(down, repeat, &touch)
				    : scr == SCR_GRID     ? grid_update(down, repeat, &touch)
				    : scr == SCR_BOX      ? box_update(down, repeat, &touch)
				    : scr == SCR_ACH      ? raview_update(down, repeat, &touch)
				    : scr == SCR_PROFILE  ? profile_update(down, repeat, &touch)
				                          : manual_update(down, repeat, &touch);
			}
			// The game an action is about: the profile's chosen one, the achievements view's, or
			// the carousel's.
			Game *act_game = scr == SCR_PROFILE ? profile_game() : scr == SCR_ACH && ach_game ? ach_game : carousel_selected();
			if (scr == SCR_PROFILE && (act == ACT_U_RENAME || act == ACT_U_CODE)) {
				act = profile_do(act);
			} else if (scr == SCR_PROFILE && act == ACT_U_PICTURE) { // the picture picker is "Who's playing?"'s
				lib_save_state();
				userscr_enter(false);
				userscr_select(users_current());
				scr = SCR_WHO;
				act = userscr_do(ACT_U_PICTURE);
			} else if (act >= ACT_U_SWITCH && act <= ACT_U_NEW) {
				act = userscr_do(act);
			}
			if (act == ACT_M_FIRST || act == ACT_M_FIT) {
				manual_option(act);
				act = ACT_NONE;
			}
			if (act == ACT_FAV) {
				Game *g = carousel_selected();
				if (g) {
					lib_toggle_fav(g);
					carousel_refilter(); // off the Favourites page if that's the page
				}
				act = ACT_NONE;
			}
			if (act != ACT_NONE) status[0] = 0;
			if (act == ACT_EXIT || act == ACT_LEAVE) break;
			if (act == ACT_HOME) {
				carousel_save();
				lib_save_state();
				home_enter();
				scr = SCR_HOME;
				slide = slide_to = 0;
			} else if (act == ACT_PROFILE) {
				profile_enter();
				scr = SCR_PROFILE;
			} else if (act == ACT_PLATFORM) {
				carousel_set_platform(home_platform());
				scr = SCR_CAROUSEL;
				slide = slide_to = 0;
			} else if (act == ACT_WHO) {
				lib_save_state();
				userscr_enter(false); // someone is playing: B comes back
				scr = SCR_WHO;
			} else if (act == ACT_SWITCHED || (act == ACT_BACK && scr == SCR_WHO)) {
				// (B: the same user, or the one an Options action signed in at start-up)
				start_user(&games);
				home_enter();
				lib_save_state();
				scr = SCR_HOME;
			} else if (act == ACT_SORT) {
				if (scr == SCR_ACH) raview_open_sort();
				else carousel_open_sort();
			} else if (act == ACT_GRID) {
				grid_enter();
				scr = SCR_GRID;
				slide_to = SLIDE_FRAMES;
			} else if (act == ACT_BACK) {
				if (scr == SCR_MANUAL) {
					close_manual = true;
					scr = manual_from;
				} else if (scr == SCR_ACH) {
					close_ach = true;
					scr = ach_from;
				} else if (scr == SCR_BOX) {
					scr = box_from;
				} else if (scr == SCR_CAROUSEL) {
					carousel_save();
					lib_save_state();
					home_enter();
					scr = SCR_HOME;
				} else {
					carousel_set_sel(carousel_sel()); // the carousel stands on the grid's game
					scr = SCR_CAROUSEL;
					slide_to = 0;
				}
			} else if (act == ACT_MANUAL || act == ACT_ZOOM) {
				Game *g = carousel_selected();
				if (g && (act == ACT_ZOOM ? manual_open_zoom(g, box_zoom_kind()) : manual_open(g))) {
					manual_from = scr;
					scr = SCR_MANUAL;
				} else {
					// short: the status line is one line (the whole story: MENU_DIR/zoom_error.txt)
					snprintf(status, sizeof(status), "%s: %s", act == ACT_ZOOM ? "Zoom" : "Manual",
					         g ? manual_open_error() : "no game chosen");
				}
			} else if (act == ACT_BOX) {
				box_from = scr;
				box_enter();
				scr = SCR_BOX;
			} else if (act == ACT_ACHIEVEMENTS) {
				if (raview_enter(act_game)) {
					ach_from = scr;
					ach_game = act_game;
					scr = SCR_ACH;
				} else {
					snprintf(status, sizeof(status), "No achievements for this game");
				}
			} else if (act == ACT_PLAY && act_game && act_game->plat == PLAT_GBA) {
				// played here: the menu waits, and comes back to where it was
				Game *g = act_game;
				lib_played(g);
				carousel_save();
				lib_save_state();
				C3D_FrameSync();
				if (scr == SCR_ACH) { // the game opens its own set (and closes it after)
					raview_leave();
					scr = ach_from;
				}
				int played = (int)(g - games.g);
				if (!gba_play(g, top, bot, status, sizeof(status))) break; // the system is closing us
				ra_index(&games);
				// Back on the game that was played, whatever the list's order now (the user saw
				// the first game after quitting one: the list is rebuilt and stood on by index).
				carousel_show_game(&games.g[played]);
				if (scr == SCR_GRID) grid_enter();
				if (scr == SCR_PROFILE) profile_enter(); // its new unlocks
				home_enter(); // its facts (B goes back to it)
			} else if (act == ACT_PLAY) {
				Game *g = act_game;
				if (g && launch_game(g, status, sizeof(status))) {
					leaving = true; // the system closes us and starts the game
					snprintf(status, sizeof(status), "Starting %.80s...", g->name);
					lib_played(g);
					carousel_save();
					lib_set("resume", 1);
					lib_set("screen", slide_to == SLIDE_FRAMES ? 1 : 0);
					lib_save_state();
				}
			}
		}

		art_frame();
		ui_frame();
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW); // waits for the last frame to be drawn
		if (close_manual) {
			manual_close();
			close_manual = false;
		}
		if (close_ach) {
			raview_leave();
			close_ach = false;
		}
		ra_frame(); // the box view's badges, a few a frame
		if (scr == SCR_PROFILE) profile_frame(); // its badges
		float s = ease((float)slide / SLIDE_FRAMES); // how far the grid has come in
		C2D_TargetClear(top, COL_BG_TOP_OUT);
		C2D_SceneBegin(top);
		if (scr == SCR_HOME) {
			home_draw_top();
		} else if (scr == SCR_WHO) {
			userscr_draw_top();
		} else if (scr == SCR_MANUAL) {
			manual_draw_top();
		} else if (scr == SCR_PROFILE) {
			profile_draw_top();
		} else if (scr == SCR_ACH) {
			raview_draw_top();
		} else if (scr == SCR_BOX) {
			box_draw_top();
		} else {
			if (s < 1) {
				C2D_ViewTranslate(-s * TOP_W, 0);
				carousel_draw_top();
				C2D_ViewReset();
			}
			if (s > 0) {
				C2D_ViewTranslate((1 - s) * TOP_W, 0);
				grid_draw_top();
				C2D_ViewReset();
			}
		}
		if (menu_active()) menu_dim_top();
		C2D_TargetClear(bot, COL_BG_BOT);
		C2D_SceneBegin(bot);
		if (pop_active()) {
			pop_draw_bottom();
		} else if (menu_active()) {
			menu_draw_bottom();
		} else if (scr == SCR_HOME) {
			home_draw_bottom(status);
		} else if (scr == SCR_WHO) {
			userscr_draw_bottom();
		} else if (scr == SCR_MANUAL) {
			manual_draw_bottom(status);
		} else if (scr == SCR_PROFILE) {
			profile_draw_bottom(status);
		} else if (scr == SCR_ACH) {
			raview_draw_bottom(status);
		} else if (scr == SCR_BOX) {
			box_draw_bottom(status);
		} else {
			if (s < 1) {
				C2D_ViewTranslate(-s * BOT_W, 0);
				carousel_draw_bottom(status);
				C2D_ViewReset();
			}
			if (s > 0) {
				C2D_ViewTranslate((1 - s) * BOT_W, 0);
				grid_draw_bottom(status);
				C2D_ViewReset();
			}
		}
		C3D_FrameEnd(0);
	}

	if (!leaving) { // a game's start saved it already, with "resume"
		carousel_save();
		lib_save_state();
	}
	C3D_FrameSync(); // the GPU is done with the last frame's textures
	if (scr == SCR_MANUAL || close_manual) manual_close();
	if (scr == SCR_ACH || close_ach) raview_leave();
	manual_cover_free();
	pic_free();
	ra_close();
	carousel_exit();
	games_free(&games);
	art_exit();
	sfx_exit();
	ui_exit();
	C2D_Fini();
	C3D_Fini();
	nsExit();
	amExit();
	gfxExit();
	return 0;
}
