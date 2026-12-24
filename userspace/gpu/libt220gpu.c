/* SPDX-License-Identifier: MIT
 * Ajustes para que phoc (wlroots) componga con la GPU en el SM-T220. Se carga con LD_PRELOAD y
 * solo actua dentro de phoc; en los programas que heredan la variable no cambia nada.
 *
 *  - pvrsrvkm no implementa PRIME en su nodo DRM: drmPrimeFDToHandle() da EINVAL siempre y wlroots
 *    lo usa para validar los dma-buf de los clientes. El renderizador los importa por su cuenta y
 *    rechaza ahi los que no sirven.
 *  - MESA_LOADER_DRIVER_OVERRIDE y GALLIUM_DRIVER=zink hacen falta para el EGL de la GPU, pero GBM
 *    tambien los lee y pediria los buffers de pantalla a la GPU: memoria no contigua, que t220-simpledrm no puede
 *    mostrar. Se pide kms_swrast solo mientras se crea el gbm_device de la
 *    pantalla: quedan buffers dumb.
 *  - Los buffers de pantalla vienen de t220-simpledrm y nada los sincroniza con la GPU (kernel 4.19
 *    sin DMA_BUF_IOCTL_IMPORT_SYNC_FILE): glFlush() pasa a glFinish() para no mostrar cuadros a medio
 *    dibujar. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* nombre del driver DRM de un fd; se pregunta por ioctl para no depender de libdrm */
#include <sys/ioctl.h>
struct t220_ver { int a, b, c; size_t nl; char *n; size_t dl; char *d; size_t el; char *e; };
static int es_driver(int fd, const char *cual)
{
   char n[32] = "";
   struct t220_ver v = { .nl = sizeof(n) - 1, .n = n };
   return !ioctl(fd, _IOWR('d', 0, struct t220_ver), &v) && !strcmp(n, cual);
}

static int en_phoc(void)
{
   static int v = -1;
   if (v < 0)
      v = !strncmp(program_invocation_short_name, "phoc", 4) &&
          strcmp(program_invocation_short_name, "phosh");
   return v;
}

int drmPrimeFDToHandle(int fd, int prime, uint32_t *h)
{
   static int (*r)(int, int, uint32_t *);
   if (!r && !(r = dlsym(RTLD_NEXT, "drmPrimeFDToHandle"))) { errno = ENOSYS; return -1; }
   int rc = r(fd, prime, h);
   if (rc && errno == EINVAL && en_phoc() && fcntl(prime, F_GETFD) != -1 &&
       !es_driver(fd, "t220-simpledrm")) {
      *h = 0;
      return 0;
   }
   return rc;
}

int drmCloseBufferHandle(int fd, uint32_t h)
{
   static int (*r)(int, uint32_t);
   if (!r && !(r = dlsym(RTLD_NEXT, "drmCloseBufferHandle"))) { errno = ENOSYS; return -1; }
   return h ? r(fd, h) : 0;
}

void *gbm_create_device(int fd)
{
   static void *(*r)(int);
   if (!r && !(r = dlsym(RTLD_NEXT, "gbm_create_device"))) { errno = ENOSYS; return NULL; }
   if (!en_phoc() || !es_driver(fd, "t220-simpledrm"))
      return r(fd);
   static const char *const v[][2] = { { "MESA_LOADER_DRIVER_OVERRIDE", "kms_swrast" },
                                        { "GALLIUM_DRIVER", "llvmpipe" } };
   char *g[2];
   for (int i = 0; i < 2; i++) {
      const char *o = getenv(v[i][0]);
      g[i] = o ? strdup(o) : NULL;
      setenv(v[i][0], v[i][1], 1);
   }
   void *d = r(fd);
   for (int i = 0; i < 2; i++) {
      if (g[i])
         setenv(v[i][0], g[i], 1);
      else
         unsetenv(v[i][0]);
      free(g[i]);
   }
   return d;
}

void glFlush(void)
{
   static void (*r)(void);
   if (!r)
      r = dlsym(RTLD_NEXT, en_phoc() ? "glFinish" : "glFlush");
   if (r)
      r();
}
