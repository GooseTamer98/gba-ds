/* What the 3DS build leaves out of GBA DS: EmulationStation and BananaOS
 * (other systems' menus). */
#include "esinteg.h"

#include <stdio.h>

bool es_present(const Config* cfg) {
	(void) cfg;
	return false;
}
bool es_integration_on(const Config* cfg) {
	(void) cfg;
	return false;
}
bool es_integration_set(const Config* cfg, bool on, char* msg, size_t msgSize) {
	(void) cfg;
	(void) on;
	if (msgSize) snprintf(msg, msgSize, "not on a 3DS");
	return false;
}
void es_integration_refresh(const Config* cfg) {
	(void) cfg;
}
bool banana_present(void) {
	return false;
}
bool banana_integration_on(void) {
	return false;
}
bool banana_integration_set(bool on, char* msg, size_t msgSize) {
	(void) on;
	if (msgSize) snprintf(msg, msgSize, "not on a 3DS");
	return false;
}
void banana_integration_refresh(void) {
}

/* The C library here is without these. */
#include <libgen.h>
#include <string.h>

char* dirname(char* path) {
	static char dot[] = ".";
	if (!path || !*path) return dot;
	size_t n = strlen(path);
	while (n > 1 && path[n - 1] == '/') path[--n] = 0;
	char* slash = strrchr(path, '/');
	if (!slash) return dot;
	if (slash == path) {
		path[1] = 0;
		return path;
	}
	*slash = 0;
	return path;
}

char* basename(char* path) {
	static char dot[] = ".";
	if (!path || !*path) return dot;
	size_t n = strlen(path);
	while (n > 1 && path[n - 1] == '/') path[--n] = 0;
	char* slash = strrchr(path, '/');
	return slash && slash[1] ? slash + 1 : path;
}

FILE* popen(const char* command, const char* mode) {
	(void) command;
	(void) mode;
	return NULL;
}

int pclose(FILE* f) {
	(void) f;
	return -1;
}

/* No network layer or PNG writer in the 3DS build (the cheat download, the Patches menu's
 * downloads and screenshots need them): they report failure. */
#include "http.h"
int http_get(const char* url, const char* userAgent, int timeoutSec, const char* outPath, char** body, size_t* len,
             char* err, size_t errSize, volatile bool* cancel) {
	(void) url, (void) userAgent, (void) timeoutSec, (void) outPath, (void) body, (void) len, (void) cancel;
	if (err && errSize) snprintf(err, errSize, "no network on the 3DS");
	return -1;
}

/* POSIX getline, which devkitARM's newlib lacks (the bug report's log tail) */
#include <stdlib.h>
#include <sys/types.h>
ssize_t getline(char** line, size_t* cap, FILE* f) {
	size_t n = 0;
	int c;
	if (!line || !cap || !f) return -1;
	if (!*line || *cap < 2) {
		char* p = realloc(*line, 128);
		if (!p) return -1;
		*line = p, *cap = 128;
	}
	while ((c = fgetc(f)) != EOF) {
		if (n + 2 > *cap) {
			char* p = realloc(*line, *cap * 2);
			if (!p) return -1;
			*line = p, *cap *= 2;
		}
		(*line)[n++] = (char) c;
		if (c == '\n') break;
	}
	if (!n) return -1;
	(*line)[n] = 0;
	return (ssize_t) n;
}

/* No upscaling filters (GPU shaders on SDL's GL context) and no widescreen downloads on the 3DS */
#include "upscale.h"
#include "widedl.h"
int upscale_factor(int filter) { return (void) filter, 0; }
bool upscale_ready(SDL_Renderer* ren) { return (void) ren, false; }
int upscale_fit(SDL_Renderer* ren, int filter) { return (void) ren, (void) filter, UPSCALE_NO_GL; }
bool upscale_filter_ready(SDL_Renderer* ren, int filter) { return (void) ren, (void) filter, false; }
SDL_Texture* upscale_run(SDL_Renderer* ren, SDL_Texture* src, int w, int h, int filter, int slot) {
	return (void) ren, (void) src, (void) w, (void) h, (void) filter, (void) slot, NULL;
}
const uint32_t* upscale_pixels(int* w, int* h) { return (void) w, (void) h, NULL; }
void upscale_forget(SDL_Renderer* ren) { (void) ren; }
const char* widedl_base(void) { return ""; }
void widedl_refresh(const char* stateDir) { (void) stateDir; }
int widedl_generation(void) { return 0; }
int widedl_for(const char* code, uint32_t fileCrc, WideEntry* out, int max) { return (void) code, (void) fileCrc, (void) out, (void) max, 0; }
const WideEntry* widedl_nearest(const WideEntry* e, int n, int w, int h) { return (void) e, (void) n, (void) w, (void) h, NULL; }
bool widedl_fetch(const WideEntry* e, const char* dir, char* err, size_t errSize) {
	(void) e, (void) dir;
	if (err && errSize) snprintf(err, errSize, "no network on the 3DS");
	return false;
}

/* WarioWare: Twisted's Linux sensor read: no sensors here (its profile reads the 3DS's gyro elsewhere or not at all) */
#include <unistd.h>
ssize_t pread(int fd, void* buf, size_t n, off_t off) { (void) fd, (void) buf, (void) n, (void) off; return -1; }
