/*
 * of_main.c — entry point for Prehistorik 2 on openfpgaOS.
 *
 * Upstream's main.c parses a command line and probes three games. A core has
 * neither a command line nor a choice of game, so this is the short version:
 * fixed options, one engine, one data path.
 */

#include "intern.h"
#include "mixer.h"
#include "sys.h"
#include "util.h"

#include "of_file.h"
#include "of_mount.h"

struct options_t g_options;

/* 320x288 is the Pocket's 1600x1440 panel at an exact 5x, so the picture fills
 * it with square pixels and no bars. The game was drawn for 200 rows; the
 * engine handles a taller screen by showing more of the level, the same way
 * its PSP profile runs at 480x272. The fixed 320x200 artwork on the title and
 * menu screens is centred, so those keep their bands. */
#define SCREEN_W 320
#define SCREEN_H 288

/* The game's sixteen data files travel as one ISO in slot 4, mounted here.
 * The engine then opens them with plain fopen, knowing nothing about it. */
static const char *DATA_PATH = "/p2";
static const char *DATA_IMAGE = "p2.iso";
#define DATA_SLOT 4

int main(int argc, char *argv[]) {
	extern struct game_t game_p2;
	struct game_t *game = &game_p2;

	(void)argc;
	(void)argv;

	g_options.start_xpos16 = -1;
	g_options.start_ypos16 = -1;
	g_options.screen_w = SCREEN_W;
	g_options.screen_h = SCREEN_H;
	g_options.jump_button = true;

	of_file_slot_register(DATA_SLOT, DATA_IMAGE);
	if (of_iso_mount(DATA_IMAGE, DATA_PATH) != 0) {
		fprintf(stdout, "Could not mount %s\n", DATA_IMAGE);
		return -1;
	}

	g_sys.init();
	g_sys.set_screen_size(GAME_SCREEN_W, GAME_SCREEN_H, game->name, 1, 0, true);
	game->res_init(DATA_PATH, GAME_SCREEN_W * GAME_SCREEN_H);
	game->snd_init();
	g_mix.init();
	game->run();
	g_mix.fini();
	game->snd_fini();
	game->res_fini();
	g_sys.fini();
	return 0;
}
