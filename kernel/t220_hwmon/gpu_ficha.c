/* Solo para Resources: solo sabe nombrar GPU por identificador PCI y esta va dentro del chip.
 * Le agrega un identificador interno (1010:8320) que apunta a la ficha real en pci.ids.t220. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
int open(const char *r, int f, ...)
{
	static int (*real)(const char *, int, ...);
	va_list a; va_start(a, f); mode_t m = va_arg(a, mode_t); va_end(a);
	if (!real) real = dlsym(RTLD_NEXT, "open");
	if (!strcmp(r, "/usr/share/hwdata/pci.ids")) { int d = real("/usr/local/share/t220/pci.ids", f, m); if (d >= 0) return d; }
	int d = real(r, f, m);
	size_t n = strlen(r);
	if (d >= 0 && !strncmp(r, "/sys/class/drm/card", 19) && n > 14 && !strcmp(r + n - 14, "/device/uevent")) {
		char b[2048]; ssize_t k = read(d, b, sizeof b - 32);
		if (k > 0 && (b[k] = 0, strstr(b, "DRIVER=pvrsrvkm"))) {
			int x = memfd_create("uevent", MFD_CLOEXEC);
			if (x >= 0) { write(x, b, k); write(x, "PCI_ID=1010:8320\n", 17); lseek(x, 0, SEEK_SET); close(d); return x; }
		}
		lseek(d, 0, SEEK_SET);
	}
	return d;
}
