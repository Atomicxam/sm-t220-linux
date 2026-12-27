/* Solo para Configuracion > Acerca de: /proc/cpuinfo con el nombre del procesador.
 * No montar nada sobre /proc/cpuinfo: rompe Flatpak (bwrap no puede montar proc). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#define F "/usr/local/share/t220/cpuinfo"
int open(const char *r, int f, ...)
{
	static int (*real)(const char *, int, ...);
	va_list a; va_start(a, f); mode_t m = va_arg(a, mode_t); va_end(a);
	if (!real) real = dlsym(RTLD_NEXT, "open");
	if (r && !strcmp(r, "/proc/cpuinfo")) { int d = real(F, f, m); if (d >= 0) return d; }
	return real(r, f, m);
}
FILE *fopen(const char *r, const char *m)
{
	static FILE *(*real)(const char *, const char *);
	if (!real) real = dlsym(RTLD_NEXT, "fopen");
	if (r && !strcmp(r, "/proc/cpuinfo")) { FILE *d = real(F, m); if (d) return d; }
	return real(r, m);
}
