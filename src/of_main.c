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

/* The game's own resolution. A taller screen fills the Pocket's panel exactly
 * at 5x, but it also shows what the rooms were never drawn to show: empty
 * space below a cave, level edges, and gate targets the camera cannot reach.
 * The picture stays as the game composed it; the panel letterboxes it. */
#define SCREEN_W 320
#define SCREEN_H 200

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
