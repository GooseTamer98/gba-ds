/* GBA DS: a GBA emulator for dual-screen handhelds that keeps the game's own
 * map on the second screen.
 *
 *   library.c  game list (the ROM folder is scanned, what it learns about each ROM is cached,
 *              and the list is kept while no folder has changed)
 *   game.c     play session, pause menu, auto save/resume
 *   mapcap.c   map capture with a shadow emulator core; profiles.c per game
 *   ui.c       windows, screens, touch/buttons, drawing
 */
#include "android.h"
#include "config.h"
#include "esde.h"
#include "esinteg.h"
#include "game.h"
#include "library.h"
#include "logo.h"
#include "paths.h"
#include "ui.h"
#include "ra.h"
#include "update.h"
#include "clocks.h"
#include "i18n.h"
#ifdef __wasi__
#include "mapcap.h"
#include "climb.h"
#endif
#include "emu.h"
#include "profiles.h"

#include <dirent.h>
#include <libgen.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* true if the folder has a .png in it */
static bool dir_has_png(const char* path) {
	DIR* d = opendir(path);
	if (!d) return false;
	bool found = false;
	struct dirent* e;
	while (!found && (e = readdir(d))) {
		size_t n = strlen(e->d_name);
		found = n > 4 && !strcasecmp(e->d_name + n - 4, ".png");
	}
	closedir(d);
	return found;
}

static void on_signal(int sig) {
	(void) sig;
	uiQuit = 1;
}

#if defined(__linux__) && !defined(__ANDROID__) && defined(__GLIBC__)
#include <execinfo.h>
/* A crash: where it was, into the log (for reports from systems we can't
 * run ourselves); then the default action. */
static void on_crash(int sig) {
	char msg[64];
	int n = snprintf(msg, sizeof(msg), "crashed: signal %d; backtrace:\n", sig);
	if (write(2, msg, n) < 0) { /* (nothing to do) */ }
	void* frames[48];
	int k = backtrace(frames, 48);
	backtrace_symbols_fd(frames, k, 2);
	signal(sig, SIG_DFL);
	raise(sig);
}
#endif

#ifdef __3DS__
#include <errno.h>
#include <3ds/types.h>
#include <3ds/env.h>
#include <3ds/os.h>
#include <3ds/allocator/linear.h>
#include <sys/stat.h>
#include <3ds/svc.h>
#include <3ds/services/apt.h>
#include <time.h>
/* a fixed amount of integer work, timed: the same figure on every run of the same CPU mode */
static double n3ds_cpu_bench(void) {
	struct timespec t0, t1;
	volatile unsigned x = 12345;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (unsigned i = 0; i < 6000000u; ++i) x = x * 1664525u + 1013904223u + i;
	clock_gettime(CLOCK_MONOTONIC, &t1);
	return (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
}
static void n3ds_exit_note(void) {
	fprintf(stderr, "exit: heap %u KB, linear free %u KB\n", (unsigned) (envGetHeapSize() >> 10), (unsigned) (linearSpaceFree() >> 10));
	fflush(stderr);
}
#endif

int main(int argc, char** argv) {
#ifdef __wasi__
	/* the web player's capture worker: GBADS_CAPTURE_SERVE=CODE, the ROM last,
	 * GBADS_CAPTURE_TIGHT=1 for the tight crop (mapcap.c) */
	if (getenv("GBADS_CAPTURE_SERVE") && argc > 1) {
		const char* t = getenv("GBADS_CAPTURE_TIGHT");
		return mapcap_web_serve(argv[argc - 1], getenv("GBADS_CAPTURE_SERVE"), t && *t == '1');
	}
	/* the web player's climb worker: GBADS_CLIMB_SERVE=CODE, the ROM last (climb.c) */
	if (getenv("GBADS_CLIMB_SERVE") && argc > 1) return climb_web_serve(argv[argc - 1], getenv("GBADS_CLIMB_SERVE"));
#endif
	for (int i = 1; i < argc; ++i) {
		if (!strcmp(argv[i], "--version")) {
			printf("GBA DS %s\n", GBADS_VERSION);
			return 0;
		}
		/* --supported ROM: exit 0 if GBA DS has second-screen support for the
		 * game (a profile for its code), 1 if not, 2 if it can't be read
		 * (BananaOS's banana-play.sh: other games go to RetroArch) */
		if (!strcmp(argv[i], "--supported") && i + 1 < argc) {
			char code[5];
			if (!emu_rom_file_code(argv[i + 1], code)) return 2;
			bool yes = profile_find(code) != NULL;
			printf("%s: %s\n", code, yes ? "supported" : "not supported");
			return yes ? 0 : 1;
		}
	}
#ifdef __ANDROID__
	/* GBA DS's folder where the player chose it (Settings > Folders), its
	 * files moved there first if it's new: before the log, which goes in it */
	android_data_setup();
	android_init_log();
#endif
#ifdef __3DS__
	/* no console on the 3DS: the log goes to the SD card, line by line, so a crash still leaves it */
	errno = 0;
	int mkRes = mkdir("sdmc:/gba-ds", 0777), mkErr = errno;
	if (!envIsHomebrew()) (void) chdir("sdmc:/gba-ds"); /* started as a CIA: no folder of its own to work in (a .3dsx starts in its own) */
	errno = 0;
	FILE* logf = freopen("sdmc:/gba-ds/log.txt", "w", stderr);
	int logErr = errno;
	if (!logf) logf = freopen("sdmc:/gba-ds-log.txt", "w", stderr); /* the folder couldn't be made: the card's root */
	/* the log is kept in memory and written to the card in blocks: a write to the card can stall for tens of ms, a hitch in the game
	 * each time a line was written line by line; it is flushed when a game starts and ends, at a few counted frames, at exit and
	 * when the app aborts (n3ds_compat.c) */
	static char logBuf[16384];
	if (logf) setvbuf(stderr, logBuf, _IOFBF, sizeof(logBuf));
	FILE* boot = fopen("sdmc:/gba-ds-boot.txt", "w"); /* says what the lines above did, even when no log could be made */
	if (boot) {
		fprintf(boot, "GBA DS %s (3DS)\nmkdir sdmc:/gba-ds: %d (errno %d)\nlog in the folder: %s (errno %d)\nlog at all: %s\n", GBADS_VERSION, mkRes,
		        mkErr, logErr ? "no" : "yes", logErr, logf ? "yes" : "no");
		fclose(boot);
	}
	atexit(n3ds_exit_note);
	{
		/* does the fast mode take effect? the same loop, timed before and after asking for it (about 3x quicker at 804 MHz) */
		bool isNew = false;
		Result nr = APT_CheckNew3DS(&isNew);
		double before = n3ds_cpu_bench();
		osSetSpeedupEnable(true); /* the New 3DS's 804 MHz and 4 MB L2 cache (268 MHz otherwise); no effect on an Old 3DS */
		svcSleepThread(100 * 1000 * 1000LL);
		double after = n3ds_cpu_bench();
		fprintf(stderr, "New 3DS: %s (APT result %08lX); CPU test %.1f ms before the speed-up, %.1f ms after (%.1fx)\n", isNew ? "yes" : "no",
		        (unsigned long) nr, before, after, after > 0 ? before / after : 0.0);
	}
	fprintf(stderr, "heap %u KB, linear free %u KB\n", (unsigned) (envGetHeapSize() >> 10), (unsigned) (linearSpaceFree() >> 10));
#endif
	fprintf(stderr, "GBA DS %s\n", GBADS_VERSION);
	Config cfg;
	config_defaults(&cfg);
#ifdef __ANDROID__
	android_config_defaults(&cfg);
#endif

	char exeDir[1024] = ".";
	char exe[1024];
	ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
	if (n > 0) {
		exe[n] = 0;
		snprintf(exeDir, sizeof(exeDir), "%s", dirname(exe));
	}
	/* GBADS_HOME: the app's folder when the executable runs from a copy
	 * elsewhere (launch.sh, where the card won't run programs) */
	const char* homeOverride = getenv("GBADS_HOME");
	if (homeOverride && homeOverride[0]) snprintf(exeDir, sizeof(exeDir), "%s", homeOverride);
#ifdef __ANDROID__
	/* the executable is Android's app_process: use the app's own folder */
	if (android_home()) snprintf(exeDir, sizeof(exeDir), "%s", android_home());
#endif

	/* defaults < gba-ds.cfg < states/prefs.cfg (choices made in the menu),
	 * library.cfg and hotkeys.cfg (the game list's Settings) < command line */
	char path[1100];
	const char* configOverride = getenv("GBADS_CONFIG"); /* (the web player and State Saver: this one file, no data-folder.cfg) */
	if (configOverride) {
		config_load_file(&cfg, configOverride);
	} else {
		snprintf(path, sizeof(path), "%s/gba-ds.cfg", exeDir);
		config_load_file(&cfg, path);
		if (getenv("HOME")) {
			snprintf(path, sizeof(path), "%s/.config/gba-ds/gba-ds.cfg", getenv("HOME"));
			config_load_file(&cfg, path);
		}
#if !defined(__ANDROID__) && !defined(__wasi__)
		/* data-folder.cfg: data_dir, where GBA DS keeps its own files (in a
		 * file of its own, which neither the zip nor an update has) */
		snprintf(path, sizeof(path), "%s/data-folder.cfg", exeDir);
		config_load_file(&cfg, path);
#endif
	}
	if (!config_parse_args(&cfg, argc, argv)) {
		config_usage(argv[0]);
		return 1;
	}
	/* GBA DS's data folder (states/, cheats/, overlays/, logos/...): the
	 * app's folder, or data_dir, moved there when that changes (paths.c) */
	char dataDir[480];
	snprintf(dataDir, sizeof(dataDir), "%s", exeDir);
#if !defined(__ANDROID__) && !defined(__wasi__)
	snprintf(path, sizeof(path), "%s/data-folder.cfg", exeDir);
	data_dir_setup(exeDir, configOverride ? NULL : path, cfg.dataDir, false, dataDir, sizeof(dataDir));
#endif
	if (strcmp(dataDir, exeDir) || data_dir_note()[0])
		fprintf(stderr, "data folder: %s%s%s\n", dataDir, data_dir_note()[0] ? " - " : "", data_dir_note());
	if (!cfg.assetDir[0]) snprintf(cfg.assetDir, sizeof(cfg.assetDir), "%s", dataDir);
	if (!cfg.patchDir[0]) snprintf(cfg.patchDir, sizeof(cfg.patchDir), "%s/patches", cfg.assetDir); /* GEN-9 */
	if (!cfg.stateDir[0]) snprintf(cfg.stateDir, sizeof(cfg.stateDir), "%s/states", dataDir);
	/* a first install: no states folder yet, or an empty one (every run of GBA DS leaves its caches and
	 * settings there); the language question is asked, once (issue #92) */
	bool firstInstall = true;
	{
		DIR* d = opendir(cfg.stateDir);
		struct dirent* e;
		while (d && firstInstall && (e = readdir(d)) != NULL) firstInstall = e->d_name[0] == '.';
		if (d) closedir(d);
	}
	mkdirs(cfg.stateDir);
	snprintf(path, sizeof(path), "%s/prefs.cfg", cfg.stateDir);
	/* (map_interval and show_fps were left to gba-ds.cfg until v1.5.4; the game list's Settings can change them now) */
	config_load_file(&cfg, path);
	/* the game list's Settings (Android: the ROM folder) */
	snprintf(path, sizeof(path), "%s/library.cfg", cfg.stateDir);
	config_load_file(&cfg, path);
	/* Settings > Hotkeys */
	snprintf(path, sizeof(path), "%s/hotkeys.cfg", cfg.stateDir);
	config_load_file(&cfg, path);
	config_parse_args(&cfg, argc, argv);
	if (firstInstall && library_language_ask_built()) {
		/* kept as pending in prefs.cfg, so a first run that never reaches the game list or the pause menu asks next time */
		cfg.languageAsked = false;
		snprintf(path, sizeof(path), "%s/prefs.cfg", cfg.stateDir);
		const char* kv[1][2] = { { "language_asked", "0" } };
		config_kv_update(path, "# written by gba-ds's menus; overrides gba-ds.cfg", 1, kv);
		fprintf(stderr, "first install: the language will be asked\n");
	} else if (!cfg.languageAsked && !library_language_ask_built()) {
		cfg.languageAsked = true; /* (pending from a build that asks, now run by one that doesn't) */
	}
	library_bios_apply(&cfg);
	emu_solar_level = cfg.solarLevel; /* (the sun sensor's reading, Boktai) */
	if (cfg.overlayMode == OVM_LEGACY) {
		/* overlays = top / both... from before v1.5 (the player's PNGs, which
		 * had no bezel to fall back on): Custom if overlays/ has any, else
		 * the generated bezel */
		snprintf(path, sizeof(path), "%s/overlays", cfg.assetDir);
		cfg.overlayMode = dir_has_png(path) ? OVM_CUSTOM : OVM_GENERATED;
	}

#ifndef __ANDROID__
	/* keep EmulationStation's entry for GBA DS current, if it's switched on */
	es_integration_refresh(&cfg);
	banana_integration_refresh();
#else
	/* and ES-DE's, on Android (ES-DE's RetroArch SAF mode may have changed) */
	esde_integration_refresh();
#endif

#if defined(__linux__) && !defined(__ANDROID__) && defined(__GLIBC__)
	void* warm[1];
	backtrace(warm, 1); /* (the first call loads libgcc and may allocate: not inside a crash) */
	signal(SIGSEGV, on_crash);
	signal(SIGBUS, on_crash);
	signal(SIGILL, on_crash);
	signal(SIGFPE, on_crash);
	signal(SIGABRT, on_crash);
#endif
	/* the Performance setting (clocks.c; the game list's Settings) */
	if (cfg.perfMax || clocks_available()) clocks_set(cfg.perfMax);
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGHUP, on_signal);

	/* the interface's language (Settings > System > Language): before anything is drawn */
	i18n_init(cfg.language);

#ifdef __3DS__
	/* whatever gba-ds.cfg holds: these two decide whether the game is smooth on the ARM11 (rewind's states don't fit the heap) */
	cfg.rewind = false;
	cfg.frameBuffer = true;
#endif
	if (!ui_init(&cfg, true)) return 1;
	ui_language_changed(); /* (the fonts the language's script needs) */
	ui_accent(cfg.accent);
	ui_theme(cfg.lightTheme);
	ui_brightness(cfg.brightTop, cfg.brightBottom);
	ra_init(&cfg); /* signs in to RetroAchievements in the background */
	update_init(&cfg, exeDir, argc, argv);
#ifdef __ANDROID__
	fprintf(stderr, "startup: screens ready\n"); /* logcat's timestamps time the start-up steps */
#endif
	if (cfg.inputScript[0]) ui_load_script(cfg.inputScript);

	if (cfg.rom[0]) {
		ui_game_prepare(&cfg, cfg.rom);
		while (game_run(&cfg, cfg.rom, false) == GAME_RELOAD && !uiQuit) fprintf(stderr, "restarting %s\n", cfg.rom);
	} else {
		char rom[1024];
		while (!uiQuit && library_run(&cfg, rom, sizeof(rom))) {
			fprintf(stderr, "starting %s\n", rom);
#ifdef __3DS__
			fflush(stderr); /* (the log is in memory: this line is on the card before the game starts) */
#endif
			ui_game_prepare(&cfg, rom);
			enum GameExit x;
			while ((x = game_run(&cfg, rom, true)) == GAME_RELOAD && !uiQuit) fprintf(stderr, "restarting %s\n", rom);
			fprintf(stderr, "game_run returned %d (uiQuit %d)\n", (int) x, (int) uiQuit);
#ifdef __3DS__
			fflush(stderr);
#endif
			if (x == GAME_QUIT_APP) break;
		}
	}
	logo_shutdown();
	ra_shutdown();
	ui_shutdown();
	if (cfg.perfMax) clocks_set(false); /* (the governors as they were) */
	return update_restart_if_installed(); /* an update was installed: start it */
}
