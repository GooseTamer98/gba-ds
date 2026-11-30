/* Nintendo 3DS only (scripts/build-3ds.sh, docs/3DS.md): the few POSIX calls libctru's newlib lacks.
 * Updates and downloads (spawning curl) aren't part of the 3DS build, so those calls just fail. */
#ifdef __3DS__
#include <3ds.h>
#include <pthread.h>
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/* libctru gives the main thread a stack of __stacksize__ bytes, carved out of the heap (default 32 KB). The PNG decoder
 * (stb_image, the app's artwork) alone needs more than that: the first test build ran off the bottom of it. */
unsigned int __stacksize__ = 1024 * 1024;

char* dirname(char* path) {
	static char dot[] = ".";
	if (!path || !*path) return dot;
	char* end = path + strlen(path);
	while (end > path + 1 && end[-1] == '/') *--end = 0;
	char* slash = strrchr(path, '/');
	if (!slash) return dot;
	if (slash == path) { path[1] = 0; return path; }
	while (slash > path && slash[-1] == '/') --slash;
	*slash = 0;
	return path;
}

/* paths.c calls libgen's basename; with _GNU_SOURCE newlib's string.h renames the GNU one to __gnu_basename,
 * so the plain symbol is defined here under an assembler label */
char* n3ds_basename(const char* path) __asm__("basename");
char* n3ds_basename(const char* path) {
	if (!path || !*path) return (char*) ".";
	const char* slash = strrchr(path, '/');
	return (char*) ((slash && slash[1]) ? slash + 1 : path);
}

ssize_t pread(int fd, void* buf, size_t n, off_t off) {
	off_t cur = lseek(fd, 0, SEEK_CUR);
	if (cur < 0 || lseek(fd, off, SEEK_SET) < 0) return -1;
	ssize_t r = read(fd, buf, n);
	lseek(fd, cur, SEEK_SET);
	return r;
}

int futimens(int fd, const struct timespec t[2]) {
	(void) fd; (void) t;
	return 0;
}

int pipe(int fds[2]) { (void) fds; errno = ENOSYS; return -1; }
pid_t waitpid(pid_t pid, int* st, int opt) { (void) pid; (void) st; (void) opt; errno = ECHILD; return -1; }
int execv(const char* path, char* const argv[]) { (void) path; (void) argv; errno = ENOSYS; return -1; }
FILE* popen(const char* cmd, const char* mode) { (void) cmd; (void) mode; errno = ENOSYS; return NULL; }
int pclose(FILE* f) { (void) f; return -1; }

int posix_spawn_file_actions_init(posix_spawn_file_actions_t* fa) { (void) fa; return 0; }
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t* fa) { (void) fa; return 0; }
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t* fa, int fd, const char* p, int o, mode_t m) { (void) fa; (void) fd; (void) p; (void) o; (void) m; return 0; }
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t* fa, int a, int b) { (void) fa; (void) a; (void) b; return 0; }
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t* fa, int fd) { (void) fa; (void) fd; return 0; }
int posix_spawnattr_init(posix_spawnattr_t* at) { (void) at; return 0; }
int posix_spawnattr_destroy(posix_spawnattr_t* at) { (void) at; return 0; }
int posix_spawnattr_setflags(posix_spawnattr_t* at, short f) { (void) at; (void) f; return 0; }
int posix_spawnattr_setsigmask(posix_spawnattr_t* at, const sigset_t* s) { (void) at; (void) s; return 0; }
int posix_spawnattr_setsigdefault(posix_spawnattr_t* at, const sigset_t* s) { (void) at; (void) s; return 0; }
int posix_spawnp(pid_t* pid, const char* f, const posix_spawn_file_actions_t* fa, const posix_spawnattr_t* at, char* const argv[], char* const envp[]) {
	(void) pid; (void) f; (void) fa; (void) at; (void) argv; (void) envp;
	return ENOSYS;
}

/* The New 3DS has four cores; the app runs on core 0, and a thread libctru's pthread_create makes stays on it, sharing it
 * with the game. The worker threads are made on the spare cores 2 and 3 (the way PokeDaisy's 3DS port places its renderer),
 * each by its role, which the code that starts the thread sets first in n3ds_thread_role:
 *   0 (the default) background work (map and logo captures, checksums, the copies' workers): core 3, at a lower priority
 *     than the game's threads, so it can never keep them waiting (a capture on the emulation thread's core held that
 *     thread up for seconds);
 *   1 the emulation thread of the frame buffer mode: core 2, which it has to itself;
 *   2 a thread the game depends on at once (the keeper, which keeps the game and its sound going while a screen is
 *     presented): core 3, at the game's priority.
 * The usual pthread_create if that fails. libctru's pthread_t is its Thread, so pthread_join and pthread_detach work. */
int n3ds_thread_role;
extern int __real_pthread_create(pthread_t* thread, const pthread_attr_t* attr, void* (*fn)(void*), void* arg);
#define N3DS_WORKER_STACK (256 * 1024)
int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attr, void* (*fn)(void*), void* arg) {
	static int isNew = -1;
	const int role = n3ds_thread_role;
	n3ds_thread_role = 0;
	if (isNew < 0) {
		bool n = false;
		isNew = R_SUCCEEDED(APT_CheckNew3DS(&n)) && n ? 1 : 0;
	}
	if (isNew) {
		s32 prio = 0x30;
		svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
		if (role == 0 && prio + 8 <= 0x3F) prio += 8;
		const int core = role == 1 ? 2 : 3;
		Thread t = threadCreate((ThreadFunc) (void*) fn, arg, N3DS_WORKER_STACK, prio, core, false);
		if (t) {
			fprintf(stderr, "thread: role %d started on core %d (priority %02X)\n", role, core, (unsigned) prio);
			*thread = (pthread_t) t;
			return 0;
		}
		fprintf(stderr, "thread: no spare core, started the usual way\n");
	}
	return __real_pthread_create(thread, attr, fn, arg);
}

/* assert() and friends end in abort(): the log's last lines (the assertion's message) are written first */
extern void __real_abort(void);
void __wrap_abort(void) {
	fflush(stderr);
	__real_abort();
	for (;;) {}
}

/* A picture the app drew (RGBA8888, w x h, stride in pixels) onto a 3DS screen: screen 0 the top, 1 the bottom. The 3DS keeps its
 * screens turned a quarter, so the copy writes 8 rows of the picture at a time as one 8-pixel run of a framebuffer column (every
 * cache line written whole); the same copy as SDL's 3DS present uses (scripts/build-3ds.sh), without SDL's window. */
void n3ds_present_surface(int screen, const uint32_t* src, int sw, int sh, int stride) {
	const gfxScreen_t scr = screen ? GFX_BOTTOM : GFX_TOP;
	u16 fw = 0, fh = 0;
	u32* dest = (u32*) gfxGetFramebuffer(scr, GFX_LEFT, &fw, &fh);
	if (!dest) return;
	const int dw = fw, rows = dw < sh ? dw : sh, cols = (int) fh < sw ? (int) fh : sw;
	int y0 = 0;
	for (; y0 + 8 <= rows; y0 += 8) {
		const u32* s = src + (size_t) y0 * stride;
		u32* d = dest + (dw - 1 - y0 - 7);
		for (int x = 0; x < cols; ++x) {
			u32* o = d + (size_t) dw * x;
			o[7] = s[x];
			o[6] = s[x + stride];
			o[5] = s[x + 2 * stride];
			o[4] = s[x + 3 * stride];
			o[3] = s[x + 4 * stride];
			o[2] = s[x + 5 * stride];
			o[1] = s[x + 6 * stride];
			o[0] = s[x + 7 * stride];
		}
	}
	for (int y = y0; y < rows; ++y) {
		for (int x = 0; x < cols; ++x) dest[dw - y - 1 + (size_t) dw * x] = src[x + (size_t) y * stride];
	}
	GSPGPU_FlushDataCache(dest, (u32) fw * fh * 4);
	gfxScreenSwapBuffers(scr, false);
}

/* getline (POSIX 2008), which devkitARM's C library doesn't declare */
ssize_t n3ds_getline(char** lineptr, size_t* n, FILE* stream) {
	if (!lineptr || !n || !stream) return -1;
	if (!*lineptr || !*n) {
		*n = 128;
		char* b = realloc(*lineptr, *n);
		if (!b) return -1;
		*lineptr = b;
	}
	size_t len = 0;
	int c;
	while ((c = fgetc(stream)) != EOF) {
		if (len + 2 > *n) {
			size_t cap = *n * 2;
			char* b = realloc(*lineptr, cap);
			if (!b) return -1;
			*lineptr = b, *n = cap;
		}
		(*lineptr)[len++] = (char) c;
		if (c == '\n') break;
	}
	if (!len) return -1;
	(*lineptr)[len] = 0;
	return (ssize_t) len;
}
#endif
