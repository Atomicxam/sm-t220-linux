/* Solo para la sesion GNOME (LD_PRELOAD). himax trae ID_INPUT_MOUSE=1 en el dispositivo padre
 * y libinput lo mira: lo trata como raton (cursor, sin modo tactil ni rotacion). Se lo oculta. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stddef.h>
#include <string.h>
struct udev_device;
typedef const char *(*get_t)(struct udev_device *, const char *);

const char *udev_device_get_property_value(struct udev_device *d, const char *key)
{
	static get_t real, attr;
	if (!real || !attr) {
		/* por el handle: sirve tambien si libudev llego por dlopen (RTLD_LOCAL) */
		void *h = dlopen("libudev.so.1", RTLD_NOW);
		if (h) {
			attr = (get_t)dlsym(h, "udev_device_get_sysattr_value");
			real = (get_t)dlsym(h, "udev_device_get_property_value");
		}
	}
	if (!real) return NULL;
	if (attr && key && !strcmp(key, "ID_INPUT_MOUSE")) {
		const char *n = attr(d, "name");
		if (n && !strcmp(n, "himax-touchscreen")) return NULL;
	}
	return real(d, key);
}
