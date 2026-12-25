/* Copyright (C) 2023 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
#include <getopt.h>

#include <SDL.h>

#include "ai5.h"
#include "ai5/arc.h"
#include "ai5/game.h"
#include "nulib/file.h"
#include "nulib/string.h"
#include "nulib/utfsjis.h"
#include "nulib/vector.h"

#include "asset.h"
#include "audio.h"
#include "cursor.h"
#include "debug.h"
#include "game.h"
#include "gfx.h"
#include "ini.h"
#include "input.h"
#include "memory.h"
#include "retrom_encoding.h"
#include "retrom_text_hook.h"
#include "savedata.h"
#include "vm.h"
#ifdef __EMSCRIPTEN__
#include "retrom_host.h"
#include "retrom_wasmfs.h"
#endif

#include "version.h"

static bool cfg_has_itemwin = false;
static bool cfg_has_shuusaku_env = false;

#define DEFAULT_MSG_SKIP_DELAY 16
struct config config = {
	// XXX: Different games have different defaults for bMESTYPE/bDATATYPE.
	//      We follow Kakyuusei here because that's the only game (so far) that relies
	//      on the default rather than an explicit value in AI5WIN.ini
	.mes = { .mes_type = 1 },
	.data = { .data_type = 0 },
	.font_face = -1,
	.transition_speed = 1.0,
	.msg_skip_delay = DEFAULT_MSG_SKIP_DELAY,
	.volume.music = -1,
	.volume.se = -1,
	.volume.effect = -1,
	.volume.voice = -1,
	.controller = {
		.enabled = true,
		.dead_zone = 0.15f,
		.cursor_speed = 16,
		.left_stick = CONFIG_STICK_CURSOR,
		.right_stick = CONFIG_STICK_CURSOR,
	},
};
bool yuno_eng = false;

static enum config_stick_behavior parse_stick_behavior(const char *str)
{
	if (!strcasecmp(str, "DISABLED"))
		return CONFIG_STICK_DISABLED;
	if (!strcasecmp(str, "CURSOR"))
		return CONFIG_STICK_CURSOR;
	if (!strcasecmp(str, "DPAD"))
		return CONFIG_STICK_DPAD;
	WARNING("Invalid stick configuration: \"%s\"", str);
	return CONFIG_STICK_DISABLED;
}

static int cfg_handler(void *user, const char *section, const char *name, const char *value)
{
	struct config *config = user;

#define MATCH(s, n) (!strcasecmp(section, s) && !strcasecmp(name, n))
	// [CONFIG]
	if (MATCH("CONFIG", "TITLE")) {
		config->title = sjis_cstring_to_utf8(value, strlen(value));
	} else if (MATCH("CONFIG", "STARTMES") || MATCH("Common", "StartMes")) {
		config->start_mes = string_new(value);
	} else if (MATCH("CONFIG", "VOICE")) {
		config->voice = atoi(value);
	} else if (MATCH("CONFIG", "SOUND")) {
		config->sound = atoi(value);
	} else if (MATCH("CONFIG", "MUSIC")) {
		config->music = atoi(value);
	} else if (MATCH("CONFIG", "EFFECT")) {
		config->effect = atoi(value);
	} else if (MATCH("CONFIG", "SCREEN")) {
		config->screen = atoi(value);
	} else if (MATCH("CONFIG", "bNOTIFY")) {
		config->notify = atoi(value);
	} else if (MATCH("CONFIG", "DUNGEON")) {
		// ignore
	} else if (MATCH("CONFIG", "bDEBUG")) {
		// ignore
	} else if (MATCH("CONFIG", "FONT")) {
		// ignore
	// [FILE] / [ARC]
	} else if (MATCH("FILE", "bCDROM") || MATCH("FILE", "StdCDDrive")) {
		// ignore
	} else if (MATCH("FILE", "ARCVOICENAME0")) {
		// ignore
	} else if (MATCH("FILE", "bARCBG") || MATCH("ARC", "IsArcBg")) {
		config->file.bg.arc = atoi(value);
	} else if (MATCH("FILE", "bARCMES") || MATCH("ARC", "IsArcMes")) {
		config->file.mes.arc = atoi(value);
	} else if (MATCH("FILE", "bARCBGM") || MATCH("ARC", "IsArcMusic")) {
		config->file.bgm.arc = atoi(value);
	} else if (MATCH("FILE", "bARCVOICE") || MATCH("ARC", "IsArcVoice")) {
		config->file.voice.arc = atoi(value);
	} else if (MATCH("FILE", "bARCVOICESUB")) {
		config->file.voicesub.arc = atoi(value);
	} else if (MATCH("FILE", "bARCEFFECT") || MATCH("ARC", "IsArcEffect")) {
		config->file.effect.arc = atoi(value);
	} else if (MATCH("FILE", "bARCDATA") || MATCH("ARC", "IsArcData")) {
		config->file.data.arc = atoi(value);
	} else if (MATCH("FILE", "bARCPRIV")) {
		config->file.priv.arc = atoi(value);
	} else if (MATCH("ARC", "IsArcMam") || MATCH("ARC", "ArcMamName")) {
		// ignore newer AI5WIN MAM sprite archive keys
	} else if (MATCH("FILE", "ARCBGNAME") || MATCH("ARC", "ArcBgName")) {
		config->file.bg.name = string_new(value);
	} else if (MATCH("FILE", "ARCMESNAME") || MATCH("ARC", "ArcMesName")) {
		config->file.mes.name = string_new(value);
	} else if (MATCH("FILE", "ARCBGMNAME") || MATCH("ARC", "ArcMusicName")) {
		config->file.bgm.name = string_new(value);
	} else if (MATCH("FILE", "ARCVOICENAME") || MATCH("ARC", "ArcVoiceName")) {
		config->file.voice.name = string_new(value);
	} else if (MATCH("FILE", "ARCVOICESUBNAME")) {
		config->file.voicesub.name = string_new(value);
	} else if (MATCH("FILE", "ARCEFFECTNAME") || MATCH("ARC", "ArcEffectName")) {
		config->file.effect.name = string_new(value);
	} else if (MATCH("FILE", "ARCDATANAME") || MATCH("ARC", "ArcDataName")) {
		config->file.data.name = string_new(value);
	} else if (MATCH("FILE", "ARCSPECIALNAME")) {
		config->file.priv.name = string_new(value);
	} else if (MATCH("FILE", "CDDRV")) {
		config->file.cddrv = string_new(value);
	} else if (MATCH("FILE", "MES")) {
		config->file.mes.arc = 1;
		config->file.mes.name = string_new(value);
	} else if (MATCH("FILE", "PIC")) {
		config->file.bg.arc = 1;
		config->file.bg.name = string_new(value);
	} else if (MATCH("FILE", "SEQ")) {
		config->file.data.arc = 1;
		config->file.data.name = string_new(value);
	} else if (MATCH("FILE", "BGM")) {
		config->file.bgm.arc = 1;
		config->file.bgm.name = string_new(value);
	} else if (MATCH("FILE", "SE")) {
		config->file.effect.arc = 1;
		config->file.effect.name = string_new(value);
	} else if (MATCH("FILE", "SYSSE")) {
		config->file.sysse.arc = 1;
		config->file.sysse.name = string_new(value);
	} else if (MATCH("FILE", "MOVIE")) {
		config->file.movie.arc = 1;
		config->file.movie.name = string_new(value);
	} else if (MATCH("FILE", "VOICE")) {
		config->file.voice.arc = 1;
		config->file.voice.name = string_new(value);
	// [GRAPHICS] / [Common]
	} else if (MATCH("GRAPHICS", "bBGTYPE") || MATCH("Common", "BgType")) {
		config->graphics.bg_type = atoi(value);
	// [MES] / [Common]
	} else if (MATCH("MES", "bMESTYPE") || MATCH("Common", "MesType")) {
		config->mes.mes_type = atoi(value);
	// [DATA] / [Common]
	} else if (MATCH("DATA", "bDATATYPE") || MATCH("Common", "DataType")) {
		config->data.data_type = atoi(value);
	// [MONITOR]
	} else if (MATCH("MONITOR", "SCREEN")) {
		config->monitor.screen = atoi(value);
	// [ENV]
	} else if (MATCH("ENV", "SOUNDBGM")) {
		config->soundinfo.music = !!atoi(value);
	} else if (MATCH("ENV", "SOUNDSE")) {
		config->soundinfo.effect = !!atoi(value);
	} else if (MATCH("ENV", "SOUNDVOICE")) {
		config->soundinfo.voice = !!atoi(value);
	} else if (MATCH("ENV", "VOLUMEBGM")) {
		config->volume.music = atoi(value);
	} else if (MATCH("ENV", "VOLUMESE")) {
		config->volume.se = atoi(value);
	} else if (MATCH("ENV", "VOLUMEVOICE")) {
		config->volume.voice = atoi(value);
	} else if (MATCH("ENV", "KETTEI")) {
		config->shuusaku.kettei = !!atoi(value);
		cfg_has_shuusaku_env = true;
	// [VOLUME] / [VOLUMEINFO]
	} else if (MATCH("VOLUME", "MUSIC") || MATCH("VOLUMEINFO", "MUSIC")) {
		config->volume.music = atoi(value);
	} else if (MATCH("VOLUME", "SE") || MATCH("VOLUMEINFO", "SE")) {
		config->volume.se = atoi(value);
	} else if (MATCH("VOLUME", "EFFECT") || MATCH("VOLUMEINFO", "EFFECT")) {
		config->volume.effect = atoi(value);
	} else if (MATCH("VOLUME", "VOICE") || MATCH("VOLUMEINFO", "VOICE")) {
		config->volume.voice = atoi(value);
	// [SOUNDINFO]
	} else if (MATCH("SOUNDINFO", "MUSIC")) {
		config->soundinfo.music = atoi(value);
	} else if (MATCH("SOUNDINFO", "VOICE")) {
		config->soundinfo.voice = atoi(value);
	} else if (MATCH("SOUNDINFO", "EFFECT")) {
		config->soundinfo.effect = atoi(value);
	// [ITEMWIN]
	} else if (MATCH("ITEMWIN", "X")) {
		config->itemwin.x = atoi(value);
		cfg_has_itemwin = true;
	} else if (MATCH("ITEMWIN", "Y")) {
		config->itemwin.y = atoi(value);
		cfg_has_itemwin = true;
	// [AI5SDL2]
	} else if (MATCH("AI5SDL2", "FONT")) {
		config->font_path = strdup(value);
	} else if (MATCH("AI5SDL2", "CJKFONT")) {
		config->cjk_font_path = strdup(value);
	} else if (MATCH("AI5SDL2", "CODEPAGE")) {
		config->codepage_path = strdup(value);
	} else if (MATCH("AI5SDL2", "TEXTHOOK")) {
		config->text_hook_path = strdup(value);
	} else if (MATCH("AI5SDL2", "FONTFACE")) {
		config->font_face = atoi(value);
	} else if (MATCH("AI5SDL2", "TRANSITIONSPEED")) {
		config->transition_speed = clamp(0.0, 10.0, atof(value));
	} else if (MATCH("AI5SDL2", "MSGSKIPDELAY")) {
		config->msg_skip_delay = clamp(0, 5000, atoi(value));
	} else if (MATCH("AI5SDL2", "TEXTHOOKCLIPBOARD")) {
		config->texthook_clipboard = !!atoi(value);
	} else if (MATCH("AI5SDL2", "TEXTHOOKSTDOUT")) {
		config->texthook_stdout = !!atoi(value);
	} else if (MATCH("AI5SDL2", "NOWARPMOUSE")) {
		config->no_warp_mouse = !!atoi(value);
	} else if (MATCH("AI5SDL2", "MAPNOWALLSLIDE")) {
		config->map_no_wallslide = !!atoi(value);
	} else if (MATCH("CONTROLLER", "ENABLED")) {
		config->controller.enabled = !!atoi(value);
	} else if (MATCH("CONTROLLER", "DEADZONE")) {
		char *endptr;
		float f = strtof(value, &endptr);
		if (*value == '\0' || *endptr != '\0' || f < 0.0f || f > 1.0f)
			WARNING("Invalid value for CONTROLLER.DEADZONE: \"%s\"", value);
		else
			config->controller.dead_zone = f;
	} else if (MATCH("CONTROLLER", "CURSORSPEED")) {
		char *endptr;
		long i = strtol(value, &endptr, 10);
		if (*value == '\0' || *endptr != '\0' || i < 0 || i > 128)
			WARNING("Invalid value for CONTROLLER.CURSORSPEED: \"%s\"", value);
		else
			config->controller.cursor_speed = i;
	} else if (MATCH("CONTROLLER", "LEFTANALOG")) {
		config->controller.left_stick = parse_stick_behavior(value);
	} else if (MATCH("CONTROLLER", "RIGHTANALOG")) {
		config->controller.right_stick = parse_stick_behavior(value);
	} else if (MATCH("CONTROLLER", "LEFTTRIGGER")) {
		map_controller_button(INPUT_LTRIGGER_BUTTON,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "RIGHTTRIGGER")) {
		map_controller_button(INPUT_RTRIGGER_BUTTON,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "A")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_A,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "B")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_B,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "X")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_X,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "Y")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_Y,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "BACK")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_BACK,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "GUIDE")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_GUIDE,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "START")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_START,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "LEFTSTICK")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_LEFTSTICK,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "RIGHTSTICK")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_RIGHTSTICK,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "LEFTSHOULDER")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "RIGHTSHOULDER")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "UP")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_DPAD_UP,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "DOWN")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_DPAD_DOWN,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "LEFT")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_DPAD_LEFT,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "RIGHT")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "MISC1")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_MISC1,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "PADDLE1")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_PADDLE1,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "PADDLE2")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_PADDLE2,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "PADDLE3")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_PADDLE3,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "PADDLE4")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_PADDLE4,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "TOUCHPAD")) {
		map_controller_button(SDL_CONTROLLER_BUTTON_TOUCHPAD,
				parse_input_event_type(value));
	} else if (MATCH("CONTROLLER", "UI")) {
		config->controller.ui = !!atoi(value);
	} else {
		WARNING("Unknown INI value: %s.%s", section, name);
		return 0;
	}
#undef MATCH
	return 1;
}

static void usage(void)
{
	printf("Usage: ai5 [options] [inifile-or-directory]\n");
	printf("    --controller-cursor-speed=<n>  Set the cursor movement speed (default: 16)\n");
	printf("    --controller-dead-zone=<n>     Set the dead zone for analog stick input (default: 0.15)\n");
	printf("    --controller-disable           Disable controller input\n");
	printf("    --controller-ui                Use controller-friendly interface\n");
	printf("    -d, --debug                    Start in the debugger REPL\n");
	printf("    --cjk-font=<path>              Specify the host CJK fallback font\n");
	printf("    --codepage=<path>              Load a 131072-byte BMP text codepage table\n");
	printf("    --text-hook=<path>             Load an RTXTTHK1 binary translation table\n");
	printf("    --font                         Specify the font\n");
	printf("    --font-face=<n>                Specify the font face index\n");
	printf("    --overlay-font=<path>          Specify an overlay font with built-in CJK fallback\n");
	printf("    --game=<game>                  Specify the game to run\n");
	printf("                                   (valid options are: yuno, yuno-eng)\n");
	printf("    -h, --help                     Display this message and exit\n");
	printf("    --msg-skip-delay=<ms>          Set the message skip delay time (default: %u)\n",
			DEFAULT_MSG_SKIP_DELAY);
	printf("    --no-warp-mouse                Don't move the mouse\n");
	printf("    --texthook-clipboard           Copy text to the system clipboard\n");
	printf("    --texthook-stdout              Copy text to standard output\n");
	printf("    --transition-speed=<ms>        Set the speed of CG transition effects (default: 1.0)\n");
	printf("    --version                      Display the AI5-SDL2 version and exit\n");

	if (ai5_target_game == GAME_DOUKYUUSEI) {
		printf("    --map-no-wallslide       Don't slide character along walls of map\n");
	}

}

static _Noreturn void _usage_error(const char *fmt, ...)
{
	usage();
	puts("");

	va_list ap;
	va_start(ap, fmt);
	sys_verror(fmt, ap);
}
#define usage_error(fmt, ...) _usage_error("Error: " fmt "\n", ##__VA_ARGS__)

static void set_game(const char *name)
{
	if (!strcmp(name, "yuno-eng")) {
		yuno_eng = true;
		name = "yuno";
	}
	ai5_set_game(name);
	switch (ai5_target_game) {
	case GAME_AI_SHIMAI:
		game = &game_ai_shimai;
		break;
	case GAME_ISAKU:
		game = &game_isaku;
		break;
	case GAME_SHUUSAKU:
		game = &game_shuusaku;
		break;
#ifdef BUILD_DEBUG
	case GAME_SHANGRLIA:
		game = &game_shangrlia;
		break;
	case GAME_BEYOND:
		game = &game_beyond;
		break;
#endif
	case GAME_KAKYUUSEI:
		game = &game_kakyuusei;
		config.file.bg.arc = true;
		config.file.mes.arc = true;
		config.file.bgm.arc = true;
		config.file.voice.arc = true;
		config.file.voice2.arc = true;
		config.file.data.arc = true;
		if (!config.file.voice.name)
			config.file.voice.name = string_new("EVENT.ARC");
		if (!config.file.voice2.name)
			config.file.voice2.name = string_new("EVERY.ARC");
		break;
	case GAME_DOUKYUUSEI:
		game = &game_doukyuusei;
		break;
	case GAME_DOUKYUUSEI2:
		game = &game_doukyuusei2;
		break;
	case GAME_YUNO:
		game = &game_yuno;
		break;
	default:
		sys_error("Game \"%s\" not supported", name);
	}
}

static bool set_game_from_config(void)
{
	const char *name = NULL;
	if (!strcmp(config.title, "～この世の果てで恋を唄う少女～")) {
		name = "yuno";
	} else if (!strcmp(config.title, "この世の果てで恋を唄う少女YU-NO")) {
		name = "yuno";
	} else if (!strcmp(config.title, "YU-NO - The Girl that Chants Love at the Edge of the World")) {
		name = "yuno-eng";
	} else if (!strcmp(config.title, "ｼｬﾝｸﾞﾘﾗ")) {
		name = "shangrlia";
	} else if (!strcmp(config.title, "ｼｬﾝｸﾞﾘﾗ2")) {
		name = "shangrlia2";
	} else if (!strcmp(config.title, "遺作９８")) {
		name = "isaku";
	} else if (!strcmp(config.title, "Isaku98")) {
		name = "isaku";
	} else if (!strcmp(config.title, "AISHIMAI")) {
		name = "aishimai";
	} else if (!strcmp(config.title, "DOUKYUSEI")) {
		name = "doukyuusei";
	} else if (!strcmp(config.title, "同級生２")) {
		name = "doukyuusei2";
	} else if (!strcmp(config.title, "Be-Yond")) {
		name = "beyond";
	} else if (!strcmp(config.title, "下級生")) {
		name = "kakyuusei";
	} else if (!strcmp(config.title, "臭作")) {
		name = "shuusaku";
	}
	if (!name) {
		if (config.title && config.title[0]) {
			for (unsigned i = 0; i < ARRAY_SIZE(ai5_games); i++) {
				if (!strcmp(config.title, ai5_games[i].description)) {
					sys_error("Unsupported AI5WIN game \"%s\" (%s is not implemented in ai5-sdl2)",
							config.title, ai5_games[i].name);
				}
			}
		}
		return false;
	}
	set_game(name);
	return true;
}

static bool archive_has_ext(const char *arc_name, const char *ext)
{
	if (!arc_name || !*arc_name)
		return false;
	char *path = path_get_icase(arc_name);
	if (!path)
		return false;
	struct archive *ar = archive_open(path, ARCHIVE_RAW);
	free(path);
	if (!ar)
		return false;
	bool found = false;
	size_t ext_len = strlen(ext);
	unsigned nr = vector_length(ar->files);
	for (unsigned i = 0; i < nr; i++) {
		const char *name = vector_A(ar->files, i).name;
		if (!name) continue;
		size_t nlen = strlen(name);
		if (nlen >= ext_len && !strcasecmp(name + nlen - ext_len, ext)) {
			found = true;
			break;
		}
	}
	archive_close(ar);
	return found;
}

static bool archive_has_entry(const char *arc_name, const char *entry_name)
{
	if (!arc_name || !*arc_name || !entry_name || !*entry_name)
		return false;
	char *path = path_get_icase(arc_name);
	if (!path)
		return false;
	struct archive *ar = archive_open(path, ARCHIVE_RAW);
	free(path);
	if (!ar)
		return false;
	bool found = false;
	unsigned nr = vector_length(ar->files);
	for (unsigned i = 0; i < nr; i++) {
		const char *name = vector_A(ar->files, i).name;
		if (name && !strcasecmp(name, entry_name)) {
			found = true;
			break;
		}
	}
	archive_close(ar);
	return found;
}

static bool detect_game_structurally(const char *ini_name)
{
	const char *detected = NULL;
	if (cfg_has_shuusaku_env ||
	    (ini_name && (!strcasecmp(ini_name, "syuusaku.ini") || !strcasecmp(ini_name, "aiwin.ini")))) {
		detected = "shuusaku";
	} else if (cfg_has_itemwin) {
		detected = "isaku";
	} else {
		char *ev_arc = path_get_icase("EVENT.ARC");
		char *every_arc = path_get_icase("EVERY.ARC");
		if (ev_arc && every_arc) {
			detected = "kakyuusei";
		}
		free(ev_arc);
		free(every_arc);
	}

	if (!detected) {
		const char *bg_name = config.file.bg.name ? config.file.bg.name : "BG.ARC";
		const char *mes_name = config.file.mes.name ? config.file.mes.name : "MES.ARC";
		const char *data_name = config.file.data.name ? config.file.data.name : "DATA.ARC";
		long long flag00_size = -1;
		char *flag00 = path_get_icase("FLAG00");
		if (flag00) {
			ustat st;
			if (!stat_utf8(flag00, &st)) {
				flag00_size = (long long)st.st_size;
			}
			free(flag00);
		}
		if (archive_has_ext(bg_name, ".gpx")) {
			detected = "shuusaku";
		} else if (archive_has_ext(bg_name, ".gp8")) {
			detected = "yuno";
		} else if (archive_has_ext(bg_name, ".g16")) {
			if (flag00_size == 4096) {
				detected = "isaku";
			} else if (flag00_size == 8192 || archive_has_ext(data_name, ".ccd") ||
				   archive_has_ext(data_name, ".eve")) {
				detected = "doukyuusei";
			} else {
				detected = "doukyuusei";
			}
		} else if (archive_has_ext(bg_name, ".gp4")) {
			detected = "doukyuusei2";
		} else if (archive_has_ext(bg_name, ".gcc") || archive_has_ext("GCC.ARC", ".gcc") ||
			   archive_has_ext(mes_name, ".lib")) {
			sys_error("Unsupported AI5WIN (.GCC/.LIB) engine variant");
		} else if (archive_has_ext(bg_name, ".g24") || archive_has_ext(bg_name, ".g32")) {
			if (archive_has_entry(data_name, "FONT01.TBL") ||
			    (!archive_has_entry(data_name, "FONT.TBL") && flag00_size == 8192)) {
				sys_error("Unsupported AI5WIN (.G24/.G32) game variant");
			}
			detected = "aishimai";
		} else if (archive_has_ext(bg_name, ".mmo")) {
			sys_error("Unsupported AI5WIN 2006 (.MMO) engine variant");
		}
	}

	if (!detected)
		return false;
	NOTICE("Structurally detected AI5WIN dialect: %s", detected);
	set_game(detected);
	return true;
}

struct ini_probe {
	bool has_ai5_key;
	bool is_mmo_2006;
	char mes_arc[256];
};

static int ini_probe_handler(void *user, const char *section, const char *name, const char *value)
{
	struct ini_probe *p = user;
	if (!strcasecmp(section, "FILE") && (!strcasecmp(name, "ARCMESNAME") || !strcasecmp(name, "MES"))) {
		p->has_ai5_key = true;
		snprintf(p->mes_arc, sizeof(p->mes_arc), "%s", value);
	} else if (!strcasecmp(section, "CONFIG") && (!strcasecmp(name, "STARTMES") || !strcasecmp(name, "TITLE"))) {
		p->has_ai5_key = true;
	} else if (!strcasecmp(section, "Common") && (!strcasecmp(name, "StartMes") || !strcasecmp(name, "MesType") ||
			!strcasecmp(name, "DataType") || !strcasecmp(name, "BgType"))) {
		p->has_ai5_key = true;
	} else if (!strcasecmp(section, "ENV") && !strcasecmp(name, "KETTEI")) {
		p->has_ai5_key = true;
	} else if (!strcasecmp(section, "ARC")) {
		if (!strcasecmp(name, "ArcMesName")) {
			p->has_ai5_key = true;
			snprintf(p->mes_arc, sizeof(p->mes_arc), "%s", value);
		} else if (!strcasecmp(name, "ArcBgName")) {
			p->has_ai5_key = true;
			size_t vlen = strlen(value);
			if (vlen >= 7 && !strcasecmp(value + vlen - 7, "mmo.arc")) {
				p->is_mmo_2006 = true;
			}
		}
	}
	return 1;
}

static bool probe_ini_file(const char *path, struct ini_probe *out)
{
	memset(out, 0, sizeof(*out));
	if (ini_parse(path, ini_probe_handler, out) < 0)
		return false;
	return out->has_ai5_key;
}

static bool archive_file_exists_icase(const char *name)
{
	if (!name || !*name)
		return false;
	char *p = path_get_icase(name);
	if (!p)
		return false;
	free(p);
	return true;
}

static char *discover_game_ini(void)
{
	char *eng = path_get_icase("AI5ENG.INI");
	if (eng) {
		struct ini_probe pr;
		if (probe_ini_file(eng, &pr) && (!pr.mes_arc[0] || archive_file_exists_icase(pr.mes_arc))) {
			return eng;
		}
		free(eng);
	}

	/* Scan root directory for AI5WIN INI candidates. */
	DIR *d = opendir(".");
	if (!d)
		return NULL;

	char *base_ini = NULL;
	char base_mes[256] = {0};
	char *alt_ini = NULL;
	char alt_mes[256] = {0};
	char *first_ini = NULL;

	struct dirent *ent;
	while ((ent = readdir(d)) != NULL) {
		const char *name = ent->d_name;
		size_t nlen = strlen(name);
		if (nlen < 5 || strcasecmp(name + nlen - 4, ".ini"))
			continue;
		if (!strcasecmp(name, "AI5SDL2.INI"))
			continue;
		struct ini_probe pr;
		if (!probe_ini_file(name, &pr))
			continue;
		if (!first_ini) {
			first_ini = xstrdup(name);
		}
		if (!strcasecmp(name, "AI5WIN.INI") || !strcasecmp(name, "syuusaku.ini") || !strcasecmp(name, "aiwin.ini")) {
			if (!base_ini) {
				base_ini = xstrdup(name);
				snprintf(base_mes, sizeof(base_mes), "%s", pr.mes_arc);
			}
		} else if (pr.mes_arc[0] && archive_file_exists_icase(pr.mes_arc)) {
			/* Prefer a localized INI whose MES archive exists and is distinct from MES.ARC/vMES.ARC. */
			bool looks_localized = strcasecmp(pr.mes_arc, "MES.ARC") != 0 && strcasecmp(pr.mes_arc, "vMES.ARC") != 0;
			if (!alt_ini || looks_localized) {
				free(alt_ini);
				alt_ini = xstrdup(name);
				snprintf(alt_mes, sizeof(alt_mes), "%s", pr.mes_arc);
			}
		}
	}
	closedir(d);

	/* If an alternate INI points to a distinct existing MES archive (e.g. CHS.ARC vs MES.ARC), prefer it. */
	if (alt_ini && alt_mes[0]) {
		if (!base_ini) {
			/* If multiple non-AI5WIN INIs exist (e.g. Fanclub.ini + Hanclub.ini), prefer the localized one. */
			free(first_ini);
			return alt_ini;
		}
		if (strcasecmp(alt_mes, base_mes) != 0) {
			free(base_ini);
			free(first_ini);
			return alt_ini;
		}
	}
	free(alt_ini);
	if (base_ini) {
		free(first_ini);
		return base_ini;
	}
	if (first_ini) {
		return first_ini;
	}

	/* Fallback: scan one level of subdirectories (e.g., nested ELFIMAGE/AI5WIN.INI). */
	DIR *root_d = opendir(".");
	if (!root_d)
		return NULL;
	char *nested_ini = NULL;
	bool saw_mmo_2006 = false;
	while ((ent = readdir(root_d)) != NULL && !nested_ini) {
		if (ent->d_name[0] == '.')
			continue;
		DIR *sub = opendir(ent->d_name);
		if (!sub)
			continue;
		struct dirent *sub_ent;
		while ((sub_ent = readdir(sub)) != NULL) {
			const char *sname = sub_ent->d_name;
			size_t slen = strlen(sname);
			if (slen < 5 || strcasecmp(sname + slen - 4, ".ini"))
				continue;
			char candidate[512];
			snprintf(candidate, sizeof(candidate), "%s/%s", ent->d_name, sname);
			struct ini_probe pr;
			if (!probe_ini_file(candidate, &pr))
				continue;
			if (pr.is_mmo_2006) {
				saw_mmo_2006 = true;
				break;
			}
			nested_ini = xstrdup(candidate);
			break;
		}
		closedir(sub);
	}
	closedir(root_d);
	if (saw_mmo_2006) {
		free(nested_ini);
		sys_error("Unsupported AI5WIN 2006 (.MMO) engine variant");
	}
	return nested_ini;
}

enum {
	LOPT_HELP = 256,
	LOPT_VERSION,
	LOPT_CONTROLLER_CURSOR_SPEED,
	LOPT_CONTROLLER_DEAD_ZONE,
	LOPT_CONTROLLER_DISABLE,
	LOPT_CONTROLLER_UI,
	LOPT_DEBUG,
	LOPT_CJK_FONT,
	LOPT_CODEPAGE,
	LOPT_ENCODING,
	LOPT_FONT,
	LOPT_FONT_FACE,
	LOPT_GAME,
	LOPT_MAP_NO_WALLSLIDE,
	LOPT_NO_WARP_MOUSE,
	LOPT_MSG_SKIP_DELAY,
	LOPT_OVERLAY_FONT,
	LOPT_SAVE_DIR,
	LOPT_TEXT_HOOK,
	LOPT_TEXTHOOK_CLIPBOARD,
	LOPT_TEXTHOOK_STDOUT,
	LOPT_TRANSITION_SPEED,
};

static int saved_argc;
static char **saved_argv;
static char saved_cwd[PATH_MAX];

void restart(void)
{
#ifdef __EMSCRIPTEN__
	sys_exit(0);
#else
	if (saved_cwd[0] && chdir(saved_cwd))
		ERROR("chdir(\"%s\"): %s", saved_cwd, strerror(errno));
	execv(saved_argv[0], saved_argv);
#endif
}

int main(int argc, char *argv[])
{
#ifdef __EMSCRIPTEN__
	retrom_wasmfs_init();
#endif
	saved_argc = argc;
	saved_argv = argv;
	if (!getcwd(saved_cwd, PATH_MAX)) {
		WARNING("Failed to get cwd");
		saved_cwd[0] = '\0';
	}

	ai5_target_game = -1;
	bool have_game = false;
	char *ini_name = NULL;
	bool debug = false;

	while (1) {
		static struct option long_options[] = {
			{ "game", required_argument, 0, LOPT_GAME },
			{ "controller-cursor-speed", required_argument, 0, LOPT_CONTROLLER_CURSOR_SPEED },
			{ "controller-dead-zone", required_argument, 0, LOPT_CONTROLLER_DEAD_ZONE },
			{ "controller-disable", no_argument, 0, LOPT_CONTROLLER_DISABLE },
			{ "controller-ui", no_argument, 0, LOPT_CONTROLLER_UI },
			{ "debug", no_argument, 0, LOPT_DEBUG },
			{ "cjk-font", required_argument, 0, LOPT_CJK_FONT },
			{ "codepage", required_argument, 0, LOPT_CODEPAGE },
			{ "encoding", required_argument, 0, LOPT_ENCODING },
			{ "font", required_argument, 0, LOPT_FONT },
			{ "font-face", required_argument, 0, LOPT_FONT_FACE },
			{ "help", no_argument, 0, LOPT_HELP },
			{ "msg-skip-delay", required_argument, 0, LOPT_MSG_SKIP_DELAY },
			{ "no-warp-mouse", no_argument, 0, LOPT_NO_WARP_MOUSE },
			{ "overlay-font", required_argument, 0, LOPT_OVERLAY_FONT },
			{ "save-dir", required_argument, 0, LOPT_SAVE_DIR },
			{ "text-hook", required_argument, 0, LOPT_TEXT_HOOK },
			{ "texthook-clipboard", no_argument, 0, LOPT_TEXTHOOK_CLIPBOARD },
			{ "texthook-stdout", no_argument, 0, LOPT_TEXTHOOK_STDOUT },
			{ "transition-speed", required_argument, 0, LOPT_TRANSITION_SPEED },
			{ "version", no_argument, 0, LOPT_VERSION },
			// doukyuusei-specific
			{ "map-no-wallslide", no_argument, 0, LOPT_MAP_NO_WALLSLIDE },
			{0}
		};
		int option_index = 0;
		int c = getopt_long(argc, argv, "hd", long_options, &option_index);
		if (c == -1)
			break;

		switch (c) {
		case 'h':
		case LOPT_HELP:
			usage();
			return 0;
		case LOPT_VERSION:
			NOTICE("AI5-SDL2 version %s", AI5_SDL2_VERSION);
			sys_exit(0);
			break;
		case LOPT_GAME:
			set_game(optarg);
			have_game = true;
			break;
		case LOPT_CONTROLLER_CURSOR_SPEED: {
			char *endptr;
			long i = strtol(optarg, &endptr, 10);
			if (*optarg == '\0' || *endptr != '\0' || i < 0 || i > 128)
				WARNING("Invalid value for --controller-cursor-speed: \"%s\"",
						optarg);
			else
				config.controller.cursor_speed = i;
			break;
		}
		case LOPT_CONTROLLER_DEAD_ZONE: {
			char *endptr;
			float f = strtof(optarg, &endptr);
			if (*optarg == '\0' || *endptr != '\0' || f < 0.0f || f > 1.0f)
				WARNING("Invalid value for --controller-dead-zone: \"%s\"",
						optarg);
			else
				config.controller.dead_zone = f;
			break;
		}
		case LOPT_CONTROLLER_DISABLE:
			config.controller.enabled = false;
			break;
		case LOPT_CONTROLLER_UI:
			config.controller.ui = true;
			break;
		case 'd':
		case LOPT_DEBUG:
			debug = true;
			debug_on_error = true;
			debug_on_F12 = true;
			break;
		case LOPT_CJK_FONT:
			free(config.cjk_font_path);
			config.cjk_font_path = strdup(optarg);
			break;
		case LOPT_CODEPAGE:
			free(config.codepage_path);
			config.codepage_path = strdup(optarg);
			break;
		case LOPT_TEXT_HOOK:
			free(config.text_hook_path);
			config.text_hook_path = strdup(optarg);
			break;
		case LOPT_ENCODING:
			ai5_text_set_encoding(optarg);
			break;
		case LOPT_FONT:
		case LOPT_OVERLAY_FONT:
			free(config.font_path);
			config.font_path = strdup(optarg);
			break;
		case LOPT_FONT_FACE:
			config.font_face = atoi(optarg);
			break;
		case LOPT_MSG_SKIP_DELAY:
			config.msg_skip_delay = clamp(0, 5000, atoi(optarg));
			break;
		case LOPT_NO_WARP_MOUSE:
			config.no_warp_mouse = true;
			break;
		case LOPT_SAVE_DIR:
			savedata_set_dir(optarg);
			break;
		case LOPT_TEXTHOOK_CLIPBOARD:
			config.texthook_clipboard = true;
			break;
		case LOPT_TEXTHOOK_STDOUT:
			config.texthook_stdout = true;
			break;
		case LOPT_TRANSITION_SPEED:
			config.transition_speed = clamp(0.0, 10.0, atof(optarg));
			break;
		case LOPT_MAP_NO_WALLSLIDE:
			config.map_no_wallslide = true;
			break;
		}
	}
	argc -= optind;
	argv += optind;

	if (argc > 1)
		usage_error("Too many arguments");

	if (argc > 0) {
		ustat s;
		if (stat_utf8(argv[0], &s))
			usage_error("Couldn't read \"%s\": %s", argv[0], strerror(errno));
		if (S_ISDIR(s.st_mode)) {
			// if argv[0] is a directory, chdir to it
			if (chdir(argv[0]))
				ERROR("chdir(\"%s\"): %s", argv[0], strerror(errno));
		} else if (S_ISREG(s.st_mode)) {
			// if argv[0] is a regular file, set as ini filename and chdir
			// to directory
			char *dir = path_dirname(argv[0]);
			char *base = path_basename(argv[0]);
			if (chdir(dir))
				ERROR("chdir(\"%s\"): %s", dir, strerror(errno));
			ini_name = strdup(base);
		} else {
			usage_error("\"%s\" isn't a regular file or directory", argv[0]);
		}
	}

	// get ini filename if not specified
	if (!ini_name) {
		ini_name = discover_game_ini();
	}
	if (!ini_name)
		usage_error("Couldn't find AI5WIN.INI (not a game directory?)");

	NOTICE("Using INI file: %s", ini_name);

	// parse ini file
	if (ini_parse(ini_name, cfg_handler, &config) < 0)
		sys_error("Failed to read INI file \"%s\"\n", ini_name);

	// handle ini without title
	if (!config.title) {
		char *name = path_basename(ini_name);
		if (!strcasecmp(name, "syuusaku.ini") || !strcasecmp(name, "aiwin.ini")) {
			config.title = string_new("臭作");
		} else if (have_game) {
			config.title = string_new(ai5_games[ai5_target_game].description);
		} else {
			config.title = string_new("");
		}
	}

	// parse ai5-sdl2 ini file
	char *our_ini_name = path_get_icase("AI5SDL2.INI");
	if (our_ini_name) {
		if (ini_parse(our_ini_name, cfg_handler, &config) < 0)
			sys_error("Failed to read INI file \"%s\"\n", our_ini_name);
		free(our_ini_name);
	}

	string exe_name = file_replace_extension(ini_name, "EXE");
	config.exe_path = path_get_icase(exe_name);
	if (!config.exe_path)
		config.exe_path = path_get_icase("AI5WIN.EXE");
	string_free(exe_name);

	if (!have_game && !set_game_from_config() && !detect_game_structurally(ini_name)) {
		free(ini_name);
		usage();
		puts("");
		puts("Valid game names are:");
		for (unsigned i = 0; i < ARRAY_SIZE(ai5_games); i++) {
			printf("    %-11s - %s\n", ai5_games[i].name, ai5_games[i].description);
		}
		printf("    %-11s - %s\n", "yuno-eng", "English translation of YU-NO");
		puts("");
		sys_error("Error: No game specified");
	}
	free(ini_name);

	if (!config.start_mes)
		config.start_mes = string_new("START.MES");
#define DEFAULT_NAME(f, n) if (f.arc && !f.name) { f.name = string_new(n); }
	DEFAULT_NAME(config.file.bg, "BG.ARC");
	DEFAULT_NAME(config.file.mes, "MES.ARC");
	DEFAULT_NAME(config.file.bgm, "BGM.ARC");
	DEFAULT_NAME(config.file.voice, "VOICE.ARC");
	DEFAULT_NAME(config.file.effect, "BGM.ARC");
	DEFAULT_NAME(config.file.data, "DATA.ARC");
	DEFAULT_NAME(config.file.priv, "PRIV.ARC");
#undef DEFAULT_NAME

	// intitialize subsystems
	srand(time(NULL));
	if (config.codepage_path) {
		if (!ai5_text_load_codepage_file(config.codepage_path))
			sys_error("Failed to load text codepage \"%s\"", config.codepage_path);
		NOTICE("Loaded text codepage: %s", config.codepage_path);
	}
	if (config.cjk_font_path) {
		gfx_text_set_cjk_fallback(config.cjk_font_path);
	}
	const char *hook_path = config.text_hook_path;
	if (!hook_path && file_exists("/retrom/text_hook.bin")) {
		hook_path = "/retrom/text_hook.bin";
	}
	if (hook_path) {
		if (retrom_text_hook_load_file(hook_path)) {
			NOTICE("Loaded RTXTTHK1 translation table: %s (speakers=%zu, byId=%zu, byText=%zu, fontPriority=%d)",
			       hook_path,
			       retrom_text_hook_speaker_count(),
			       retrom_text_hook_by_id_count(),
			       retrom_text_hook_by_text_count(),
			       retrom_text_hook_font_priority() ? 1 : 0);
		} else {
			WARNING("Failed to load RTXTTHK1 translation table \"%s\"", hook_path);
		}
	}
	if (config.font_path && !file_exists(config.font_path)) {
		sys_error("Font file not found: \"%s\"", config.font_path);
	}
	asset_init();
	ai5_text_detect_from_archive(asset_get_archive(ASSET_MES));
	game->mem_init();
	gfx_init(config.title);
	gfx_text_init(config.font_path, config.font_face);
	input_init();
	cursor_init(config.exe_path);
	gfx_set_icon();
	audio_init();
	vm_init();

	if (game->init)
		game->init();

	// execute start mes file
	vm_load_mes(config.start_mes);
	if (debug)
		dbg_repl();
	game->vm.exec();
#ifdef __EMSCRIPTEN__
	retrom_notify_exit(0);
#endif
	return 0;
}
