/* Nintendo 3DS only (scripts/build-3ds.sh, docs/3DS.md): the few POSIX calls libctru's newlib lacks.
 * Updates and downloads (spawning curl) aren't part of the 3DS build, so those calls just fail. */
#ifdef __3DS__
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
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
#endif
