/* SPDX-License-Identifier: MIT
 * EXPERIMENTAL (agente A2, 25-dic-2026). Basado en libt220gpu-a.c del agente A (sin tocar el
 * original instalado userspace/gpu/libt220gpu.c). No instalado en /opt/t220-gpu; vive en
 * /opt/t220-gpu/exp/a2/.
 *
 * Corrige el Resultado nº1 incorrecto del agente A (ver RUTA-A.md, "Revision de Corvis" y
 * scripts/valla.c): la valla EGL_ANDROID_native_fence_sync SI funciona, pero el orden importa:
 *
 *   MAL (lo que hacia A):  glFlush()  -> eglCreateSyncKHR() -> eglDupNativeFenceFDANDROID()
 *   BIEN (confirmado):     eglCreateSyncKHR() -> glFlush() -> eglDupNativeFenceFDANDROID()
 *
 * Si el flush real ya vacio la cola ANTES de crear la valla, este driver PVR no tiene nada que
 * "capturar" en el punto de la valla y eglDupNativeFenceFDANDROID devuelve -1 siempre. Si el
 * flush ocurre DESPUES de crear la valla (y antes de duplicarla), la valla queda enganchada al
 * trabajo que ese flush empuja, y el fd sale valido y realmente pendiente (se señaliza cuando
 * la GPU termina, no antes). Prueba aislada: scripts/valla.c, 60/60 repeticiones.
 *
 * T220_GPU_MODE (env var, default "finish" = comportamiento actual del shim instalado):
 *   finish  -> control: glFlush de phoc se convierte en glFinish real (igual al original).
 *   flush   -> glFlush se queda como glFlush real, SIN esperar nada (cota superior de ganancia,
 *              NO seguro para pantalla real: solo para medir cuanto cuesta la espera actual).
 *   fence   -> valla nativa en el orden correcto + IN_FENCE_FD en el plano primario del
 *              siguiente drmModeAtomicCommit + NONBLOCK forzado, salvo que ese commit sea
 *              TEST_ONLY o ALLOW_MODESET (ver mas abajo: ahi se espera con poll(), nunca se
 *              manda la valla al kernel). Si la valla no se pudo crear/duplicar, o si un commit
 *              con valla adjunta falla, el shim se degrada PERMANENTEMENTE a glFinish para el
 *              resto del proceso (una sola linea de aviso, ver degrade_once()).
 *
 * T220_GPU_TRACE=/ruta -> cada glFlush, cada glFinish directo (texture.c de wlroots: ese es el
 * glFinish de gles2_texture_read_pixels, usado por screencopy/grim y por redibujos tras cambio
 * de VT -- lee pixeles por CPU, confirmado por lectura de fuente, no por suposicion) y cada
 * glTexSubImage2D quedan en ese archivo con timestamp (us, CLOCK_MONOTONIC) y duracion. Sin esa
 * variable, cero overhead de logging. El aviso de degradacion SIEMPRE sale por stderr aunque no
 * haya T220_GPU_TRACE puesto (para que quede en el log de phoc, no solo en la traza).
 *
 * Nunca toca memoria PM_FW_PROTECT ni nada fuera de estas 2 cosas (GL/EGL y DRM atomic).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <linux/sync_file.h>

/* ---------- identico al shim original: deteccion de driver y de proceso ---------- */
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

/* ---------- utilidades de trazado (solo si T220_GPU_TRACE esta puesta) ---------- */
static FILE *trace_fp(void)
{
   static FILE *f = NULL;
   static int tried = 0;
   if (!tried) {
      tried = 1;
      const char *p = getenv("T220_GPU_TRACE");
      if (p && *p)
         f = fopen(p, "a");
      if (f)
         setvbuf(f, NULL, _IOLBF, 0); /* linea por linea, no perder nada si algo crashea */
   }
   return f;
}

static long now_us(void)
{
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return (long)ts.tv_sec * 1000000L + ts.tv_nsec / 1000;
}

static void tlog(const char *fmt, ...)
{
   FILE *f = trace_fp();
   if (!f)
      return;
   va_list ap;
   fprintf(f, "%ld ", now_us());
   va_start(ap, fmt);
   vfprintf(f, fmt, ap);
   va_end(ap);
   fputc('\n', f);
}

/* ---------- degradacion permanente a glFinish, con un solo aviso ---------- */
static volatile int degraded_mode = 0; /* una vez en 1, queda en 1 para todo el proceso */

static void degrade_once(const char *fmt, ...)
{
   static volatile int ya_avisado = 0;
   if (__sync_lock_test_and_set(&degraded_mode, 1))
      return; /* ya estaba degradado, no repetir trabajo */
   if (__sync_lock_test_and_set(&ya_avisado, 1))
      return; /* carrera rara: otro hilo ya esta escribiendo el aviso */
   char buf[256];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(buf, sizeof buf, fmt, ap);
   va_end(ap);
   fprintf(stderr, "[t220gpu-a2] %s -- cayendo a glFinish el resto de la sesion\n", buf);
   tlog("DEGRADE %s", buf);
}

/* ---------- modo de glFlush ---------- */
enum t220_mode { MODE_FINISH = 0, MODE_FLUSH = 1, MODE_FENCE = 2 };
static enum t220_mode gpu_mode_raw(void)
{
   static int v = -1;
   if (v < 0) {
      const char *m = getenv("T220_GPU_MODE");
      if (m && !strcmp(m, "flush"))
         v = MODE_FLUSH;
      else if (m && !strcmp(m, "fence"))
         v = MODE_FENCE;
      else
         v = MODE_FINISH;
   }
   return v;
}

static enum t220_mode gpu_mode(void)
{
   enum t220_mode m = gpu_mode_raw();
   /* degradado => se comporta como "finish" sin importar lo que diga la env var */
   return degraded_mode ? MODE_FINISH : m;
}

/* ---------- hooks identicos al original (sin cambios funcionales) ---------- */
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

/* ---------- EGL: resolucion perezosa de los simbolos de la extension de valla nativa ---------- */
typedef void *EGLDisplay_t, *EGLSyncKHR_t, *EGLContext_t;
#define EGL_EXTENSIONS 0x3055
#define EGL_SYNC_NATIVE_FENCE_ANDROID 0x3144

static EGLSyncKHR_t (*p_eglCreateSyncKHR)(EGLDisplay_t, unsigned, const int32_t *);
static unsigned (*p_eglDestroySyncKHR)(EGLDisplay_t, EGLSyncKHR_t);
static int (*p_eglDupNativeFenceFDANDROID)(EGLDisplay_t, EGLSyncKHR_t);
static EGLDisplay_t (*p_eglGetCurrentDisplay)(void);
static const char *(*p_eglQueryString)(EGLDisplay_t, int);
static void *(*p_eglGetProcAddress)(const char *);
static void (*p_glFlush_real)(void);
static void (*p_glFinish_real)(void);

static int fence_supported = -1; /* -1 sin probar, 0 no, 1 si */

static int (*p_eglGetError_c)(void);
static int fallos_seguidos, fallos_total;
static void init_egl_syms(void)
{
   void *egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_NOLOAD);
   if (!egl)
      egl = dlopen("libEGL.so.1", RTLD_NOW);
   if (!egl)
      return;
   p_eglGetProcAddress = dlsym(egl, "eglGetProcAddress");
   p_eglGetCurrentDisplay = dlsym(egl, "eglGetCurrentDisplay");
   p_eglQueryString = dlsym(egl, "eglQueryString");
   p_eglGetError_c = dlsym(egl, "eglGetError");
   if (!p_eglGetProcAddress)
      return;
   p_eglCreateSyncKHR = (void *)p_eglGetProcAddress("eglCreateSyncKHR");
   p_eglDestroySyncKHR = (void *)p_eglGetProcAddress("eglDestroySyncKHR");
   p_eglDupNativeFenceFDANDROID = (void *)p_eglGetProcAddress("eglDupNativeFenceFDANDROID");
}

/* fd de la ultima valla creada por glFlush en modo "fence", pendiente de adjuntar al proximo
 * commit atomico. Un solo cuadro en vuelo: si llega uno nuevo sin que el anterior se haya
 * consumido en un commit (no deberia pasar con 1 commit por frame; si pasa, o si estamos en el
 * backend headless que nunca llama a drmModeAtomicCommit, se cierra el viejo aqui -- por eso el
 * fd pendiente nunca crece sin limite, queda acotado a 1 siempre). */
static int pending_fence_fd = -1;
/* cuantos glFlush(modo fence) pasaron desde el ultimo commit que consumio (o espero) una valla.
 * Si llega a ser >1 en la traza, confirma empiricamente -- no solo por lectura de GL spec -- que
 * hubo varios glFlush en el mismo cuadro antes del commit; la valla mas nueva los cubre a todos
 * porque el contexto GL es unico y en orden (misma cola), pero igual se cuenta para no asumirlo
 * ciegamente (pedido de Corvis, revision 25-dic). */
static int flushes_since_commit = 0;
static volatile int ebusy_count = 0; /* EBUSY especificamente, aparte de otros errores */

static void set_pending_fence(int fd)
{
   if (pending_fence_fd >= 0)
      close(pending_fence_fd);
   pending_fence_fd = fd;
   flushes_since_commit++;
}

static void cleanup_atexit(void)
{
   if (pending_fence_fd >= 0) {
      close(pending_fence_fd);
      pending_fence_fd = -1;
   }
}

/* Crea una valla nativa y devuelve un fd propio (independiente del objeto EGLSync, que ya se
 * destruye aqui mismo) o -1 si no se pudo. ORDEN CRITICO (ver cabecera del archivo):
 * crear -> flush real -> duplicar. Si el flush pasara antes de crear, o faltara, este driver
 * nunca tiene nada que exportar y el dup devuelve -1 siempre. */
static int create_fence_fd_1(void);
/* Si zink ya habia mandado todo por su cuenta, el flush sale vacio y no hay valla que exportar.
 * Se agrega un trabajo minimo (limpiar una textura propia de 1x1) y se reintenta: la valla de un
 * envio cubre tambien los anteriores de la misma cola. Se restaura el estado GL tocado. */
static int forzados, forzados_ok;
static int trabajo_minimo(void)
{
   static void (*gi)(unsigned, int *), (*bf)(unsigned, unsigned), (*gf)(int, unsigned *), (*gt)(int, unsigned *),
      (*bt)(unsigned, unsigned), (*ti)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *),
      (*ft)(unsigned, unsigned, unsigned, unsigned, int), (*cl)(unsigned), (*en)(unsigned), (*di)(unsigned);
   static unsigned char (*ie)(unsigned);
   static unsigned (*st)(unsigned);
   static unsigned fbo, tex;
   static void *ctx;
   static void *(*gc)(void);
   if (!gi) {
#define S(v, n) v = dlsym(RTLD_NEXT, n)
      S(bf, "glBindFramebuffer"); S(gf, "glGenFramebuffers"); S(gt, "glGenTextures"); S(bt, "glBindTexture");
      S(ti, "glTexImage2D"); S(ft, "glFramebufferTexture2D"); S(cl, "glClear"); S(en, "glEnable"); S(di, "glDisable");
      S(ie, "glIsEnabled"); S(st, "glCheckFramebufferStatus"); S(gc, "eglGetCurrentContext"); S(gi, "glGetIntegerv");
#undef S
   }
   if (!gi || !bf || !gf || !gt || !bt || !ti || !ft || !cl || !en || !di || !ie || !st || !gc)
      return 0;
   int fb = 0, tb = 0;
   gi(0x8CA6, &fb); /* FRAMEBUFFER_BINDING */
   if (!fbo || ctx != gc()) {
      ctx = gc();
      gi(0x8069, &tb);
      gt(1, &tex); bt(0x0DE1, tex);
      ti(0x0DE1, 0, 0x1908, 1, 1, 0, 0x1908, 0x1401, NULL);
      gf(1, &fbo); bf(0x8D40, fbo);
      ft(0x8D40, 0x8CE0, 0x0DE1, tex, 0);
      bt(0x0DE1, tb);
      if (st(0x8D40) != 0x8CD5) { bf(0x8D40, fb); return 0; }
   }
   bf(0x8D40, fbo);
   int sc = ie(0x0C11);
   if (sc) di(0x0C11);
   cl(0x4000);
   if (sc) en(0x0C11);
   bf(0x8D40, fb);
   return 1;
}
static int create_fence_fd(void)
{
   int fd = create_fence_fd_1();
   if (fd >= 0 || fence_supported != 1)
      return fd;
   forzados++;
   if (trabajo_minimo())
      fd = create_fence_fd_1();
   if (fd >= 0) forzados_ok++;
   tlog("FORZADO %d ok=%d", forzados, forzados_ok);
   return fd;
}
static int create_fence_fd_1(void)
{
   if (!p_eglCreateSyncKHR || !p_eglDupNativeFenceFDANDROID || !p_eglGetCurrentDisplay)
      return -1;
   EGLDisplay_t dpy = p_eglGetCurrentDisplay();
   if (!dpy)
      return -1;
   if (fence_supported == -1) {
      const char *ext = p_eglQueryString ? p_eglQueryString(dpy, EGL_EXTENSIONS) : NULL;
      fence_supported = (ext && strstr(ext, "EGL_ANDROID_native_fence_sync")) ? 1 : 0;
      tlog("fence_ext_check supported=%d", fence_supported);
   }
   if (fence_supported != 1)
      return -1;

   EGLSyncKHR_t sync = p_eglCreateSyncKHR(dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
   if (!sync) {
      tlog("fence_create FAILED");
      return -1;
   }
   /* el flush real va AQUI, entre crear y duplicar -- ese es el fix de hoy */
   if (p_glFlush_real)
      p_glFlush_real();
   int fd = p_eglDupNativeFenceFDANDROID(dpy, sync);
   if (p_eglDestroySyncKHR)
      p_eglDestroySyncKHR(dpy, sync); /* el fd duplicado ya es independiente */
   if (fd < 0) {
      if (p_eglGetError_c) p_eglGetError_c(); /* no dejarle el error a wlroots */
      tlog("fence_dup FAILED fd=%d", fd);
      return -1;
   }
   return fd;
}

/* ---------- glFlush: el punto central del experimento ---------- */
void glFlush(void)
{
   static int init_done = 0;
   if (!init_done) {
      init_done = 1;
      init_egl_syms();
      p_glFlush_real = dlsym(RTLD_NEXT, "glFlush");
      p_glFinish_real = dlsym(RTLD_NEXT, "glFinish");
      atexit(cleanup_atexit);
   }
   if (!en_phoc()) {
      if (p_glFlush_real)
         p_glFlush_real();
      return;
   }
   long t0 = now_us();
   enum t220_mode m = gpu_mode();
   if (m == MODE_FINISH) {
      if (p_glFinish_real)
         p_glFinish_real();
      tlog("flush mode=finish dt_us=%ld", now_us() - t0);
   } else if (m == MODE_FLUSH) {
      if (p_glFlush_real)
         p_glFlush_real();
      tlog("flush mode=flush dt_us=%ld", now_us() - t0);
   } else { /* MODE_FENCE */
      int fd = create_fence_fd();
      if (fd < 0) {
         /* sin valla utilizable: red de seguridad, Finish real para no arriesgar un cuadro roto.
          * Ademas, si la valla esta anunciada pero sigue sin poder crearse/duplicarse con el
          * orden ya corregido, es un error real (no "el driver no la soporta de entrada" --
          * fence_supported ya filtro eso): degradar el resto de la sesion. */
         if (p_glFinish_real)
            p_glFinish_real();
         set_pending_fence(-1);
         fallos_total++;
         /* Corvis: un cuadro sin valla ya quedo a salvo con glFinish; degradar solo si no se recupera */
         if (fence_supported == 1 && ++fallos_seguidos >= 30)
            degrade_once("30 seguidos: eglCreateSyncKHR/eglDupNativeFenceFDANDROID fallo con orden correcto");
         tlog("flush mode=fence FALLBACK_FINISH seguidos=%d total=%d dt_us=%ld", fallos_seguidos, fallos_total, now_us() - t0);
      } else {
         fallos_seguidos = 0;
         set_pending_fence(fd);
         tlog("flush mode=fence fence_fd=%d dt_us=%ld", fd, now_us() - t0);
      }
   }
}

/* glFinish llamado DIRECTO (no via glFlush). Confirmado por lectura de fuente de wlroots
 * (render/gles2/texture.c, gles2_texture_read_pixels): es el glFinish que protege la lectura de
 * pixeles por CPU antes de un glReadPixels -- lo usan grim/screencopy y los redibujos forzados
 * tras cambio de VT. Nunca se toca: siempre pasa de largo al glFinish real, sin importar
 * T220_GPU_MODE, para que esos dos casos SIEMPRE esperen de verdad (punto 4 de la tarea). Solo
 * se cronometra para saber cuanto pesa. */
void glFinish(void)
{
   static void (*r)(void);
   if (!r)
      r = dlsym(RTLD_NEXT, "glFinish");
   if (!en_phoc()) {
      if (r)
         r();
      return;
   }
   long t0 = now_us();
   if (r)
      r();
   tlog("finish_direct dt_us=%ld", now_us() - t0);
}

/* glTexSubImage2D -- subida de textura shm. Confirmado por lectura de fuente
 * (gles2_texture_update_from_buffer en render/gles2/texture.c): llama
 * wlr_buffer_begin_data_ptr_access (mapea el shm del cliente para que la CPU lo lea),
 * glTexSubImage2D con ese puntero de memoria de cliente (la llamada GLES, por spec, COPIA los
 * datos de forma sincrona al retornar -- no hay DMA diferido de un puntero de cliente) y
 * wlr_buffer_end_data_ptr_access justo despues, SIN ningun glFlush/glFinish entremedio. Por
 * eso devolver el buffer al cliente apenas termina esta funcion es seguro sin esperar a la GPU:
 * punto 3 de la tarea, confirmado, no hace falta tocar nada aqui. Solo se cronometra. */
void glTexSubImage2D(unsigned target, int level, int xoffset, int yoffset,
                      int width, int height, unsigned format, unsigned type, const void *pixels)
{
   static void (*r)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
   if (!r)
      r = dlsym(RTLD_NEXT, "glTexSubImage2D");
   if (!en_phoc()) {
      if (r)
         r(target, level, xoffset, yoffset, width, height, format, type, pixels);
      return;
   }
   long t0 = now_us();
   if (r)
      r(target, level, xoffset, yoffset, width, height, format, type, pixels);
   tlog("texsubimage w=%d h=%d dt_us=%ld", width, height, now_us() - t0);
}

/* ---------- DRM atomic: solo tiene efecto real en modo "fence" ---------- */
typedef struct _drmModeAtomicReq drmModeAtomicReq, *drmModeAtomicReqPtr;
/* Structs verificados campo a campo (orden, tipos y tamaños) contra las cabeceras OFICIALES de
 * libdrm-dev 2.4.124-2 (paquete .deb de Debian trixie, extraido sin instalar para comparar;
 * misma ABI estable que la 2.134.0 instalada en la tablet -- estos 3 structs no han cambiado en
 * libdrm desde hace años). Coinciden exactamente con lo que ya tenia el agente A: */
typedef struct { uint32_t count_props; uint32_t *props; uint64_t *prop_values; } t220_objprops;
typedef struct {
   uint32_t prop_id, flags;
   char name[32]; /* DRM_PROP_NAME_LEN, confirmado =32 en drm/drm_mode.h de la tablet */
   int count_values;
   uint64_t *values;
   int count_enums;
   void *enums;
   int count_blobs;
   uint32_t *blob_ids;
} t220_prop;
typedef struct { uint32_t count_planes; uint32_t *planes; } t220_planeres;
typedef struct {
   uint32_t count_formats; uint32_t *formats; uint32_t plane_id;
   uint32_t crtc_id, fb_id, crtc_x, crtc_y, x, y, possible_crtcs, gamma_size;
} t220_plane;

/* Confirmados leyendo /usr/include/drm/drm_mode.h de la PROPIA tablet (no copiados de memoria):
 * DRM_MODE_OBJECT_PLANE=0xeeeeeeee, DRM_MODE_ATOMIC_TEST_ONLY=0x0100,
 * DRM_MODE_ATOMIC_NONBLOCK=0x0200, DRM_MODE_ATOMIC_ALLOW_MODESET=0x0400. */
#define T220_DRM_MODE_OBJECT_PLANE 0xeeeeeeeeu
#define T220_DRM_MODE_ATOMIC_TEST_ONLY 0x0100u
#define T220_DRM_MODE_ATOMIC_NONBLOCK 0x0200u
#define T220_DRM_MODE_ATOMIC_ALLOW_MODESET 0x0400u

static int in_fence_prop_id = -2; /* -2 = sin buscar, -1 = buscado y no existe, >=0 = id */
static uint32_t in_fence_plane_id = 0;
static int in_fence_drm_fd = -1;

static void find_in_fence_prop(int fd)
{
   static t220_planeres *(*gpr)(int);
   static void (*fpr)(t220_planeres *);
   static t220_objprops *(*gop)(int, uint32_t, uint32_t);
   static void (*fop)(t220_objprops *);
   static t220_prop *(*gprop)(int, uint32_t);
   static void (*fprop)(t220_prop *);
   if (!gpr) {
      gpr = dlsym(RTLD_NEXT, "drmModeGetPlaneResources");
      fpr = dlsym(RTLD_NEXT, "drmModeFreePlaneResources");
      gop = dlsym(RTLD_NEXT, "drmModeObjectGetProperties");
      fop = dlsym(RTLD_NEXT, "drmModeFreeObjectProperties");
      gprop = dlsym(RTLD_NEXT, "drmModeGetProperty");
      fprop = dlsym(RTLD_NEXT, "drmModeFreeProperty");
   }
   in_fence_prop_id = -1;
   in_fence_drm_fd = fd;
   in_fence_plane_id = 0;
   if (!gpr || !gop || !gprop)
      return;
   t220_planeres *pr = gpr(fd);
   if (!pr)
      return;
   if (pr->count_planes != 1) {
      if (fpr)
         fpr(pr);
      tlog("in_fence_fd_prop ambiguous plane count");
      return;
   }
   for (uint32_t i = 0; i < pr->count_planes && in_fence_prop_id == -1; i++) {
      uint32_t pid = pr->planes[i];
      t220_objprops *op = gop(fd, pid, T220_DRM_MODE_OBJECT_PLANE);
      if (!op)
         continue;
      for (uint32_t j = 0; j < op->count_props; j++) {
         t220_prop *pp = gprop(fd, op->props[j]);
         if (!pp)
            continue;
         if (!strcmp(pp->name, "IN_FENCE_FD")) {
            in_fence_prop_id = (int)pp->prop_id;
            in_fence_plane_id = pid;
         }
         if (fprop)
            fprop(pp);
         if (in_fence_prop_id != -1)
            break;
      }
      if (fop)
         fop(op);
   }
   if (fpr)
      fpr(pr);
   tlog("in_fence_fd_prop fd=%d plane=%u prop_id=%d", fd, in_fence_plane_id, in_fence_prop_id);
}

int drmModeAtomicAddProperty(drmModeAtomicReqPtr req, uint32_t object_id, uint32_t property_id, uint64_t value)
{
   static int (*r)(drmModeAtomicReqPtr, uint32_t, uint32_t, uint64_t);
   if (!r)
      r = dlsym(RTLD_NEXT, "drmModeAtomicAddProperty");
   return r ? r(req, object_id, property_id, value) : -ENOSYS;
}

static int check_fence_status(int fd)
{
   struct sync_file_info info = {0};
   if (ioctl(fd, SYNC_IOC_FILE_INFO, &info) < 0)
      return -errno;
   uint32_t count = info.num_fences;
   if (count == 0 || count > 256)
      return -EIO;
   struct sync_fence_info *fences = calloc(count, sizeof(*fences));
   if (!fences)
      return -ENOMEM;
   memset(&info, 0, sizeof(info));
   info.num_fences = count;
   info.sync_fence_info = (uint64_t)(uintptr_t)fences;
   int ret = ioctl(fd, SYNC_IOC_FILE_INFO, &info);
   int result = ret < 0 ? -errno : 0;
   if (!result && (info.num_fences != count || info.status != 1))
      result = -EIO;
   for (uint32_t i = 0; !result && i < count; i++)
      if (fences[i].status != 1)
         result = -EIO;
   free(fences);
   return result;
}

static int wait_fallback_fence(int fd)
{
   const long deadline = now_us() + 2000000L;
   for (;;) {
      long remaining = deadline - now_us();
      if (remaining <= 0)
         return -ETIMEDOUT;
      struct pollfd p = { .fd = fd, .events = POLLIN };
      int ret = poll(&p, 1, (int)((remaining + 999) / 1000));
      if (ret < 0 && errno == EINTR)
         continue;
      if (ret < 0)
         return -errno;
      if (ret == 0)
         return -ETIMEDOUT;
      if ((p.revents & (POLLERR | POLLHUP | POLLNVAL)) || !(p.revents & POLLIN))
         return -EIO;
      return check_fence_status(fd);
   }
}

int drmModeAtomicCommit(int fd, drmModeAtomicReqPtr req, uint32_t flags, void *user_data)
{
   static int (*r)(int, drmModeAtomicReqPtr, uint32_t, void *);
   if (!r)
      r = dlsym(RTLD_NEXT, "drmModeAtomicCommit");
   if (!en_phoc() || gpu_mode() != MODE_FENCE || !es_driver(fd, "t220-simpledrm"))
      return r ? r(fd, req, flags, user_data) : -ENOSYS;

   /* Punto 2 de la tarea: confirmado leyendo backend/drm/atomic.c y drm.c de wlroots (fuente de
    * phoc 0.59) -- los commits normales de cuadro YA llevan NONBLOCK puesto por el propio
    * wlroots (drm.c: ".nonblock = !allow_reconfiguration && (committed & WLR_OUTPUT_STATE_BUFFER)").
    * Los commits de modeset o los TEST_ONLY (prueba de un modo antes de aplicarlo) son
    * DELIBERADAMENTE bloqueantes y nunca llevan NONBLOCK. Mandarles una valla igual seria
    * forzar NONBLOCK donde wlroots no lo quiere -- riesgo real de EBUSY o de carreras, y wlroots
    * no tiene ningun manejo de EBUSY (confirmado, no existe en todo el arbol salvo un comentario).
    * Por eso aqui NUNCA se adjunta la valla ni se fuerza NONBLOCK en esos dos casos: si hay una
    * valla pendiente, se espera de verdad con poll() (como un glFinish, pero solo en este commit
    * raro) y se cierra, y el commit se manda tal cual wlroots lo pidio. */
   if (flags & (T220_DRM_MODE_ATOMIC_TEST_ONLY | T220_DRM_MODE_ATOMIC_ALLOW_MODESET)) {
      int fence = pending_fence_fd;
      pending_fence_fd = -1;
      flushes_since_commit = 0;
      if (fence >= 0) {
         long started = now_us();
         int waited = wait_fallback_fence(fence);
         close(fence);
         tlog("atomic_commit test_or_modeset fence_wait ret=%d dt_us=%ld", waited, now_us() - started);
         if (waited < 0) {
            degrade_once("valla de test/modeset sin completar (wait=%d)", waited);
            errno = -waited;
            return waited;
         }
      }
      return r ? r(fd, req, flags, user_data) : -ENOSYS;
   }

   if (in_fence_prop_id == -2 || in_fence_drm_fd != fd)
      find_in_fence_prop(fd);

   int fence = pending_fence_fd;
   int n_flushes = flushes_since_commit;
   pending_fence_fd = -1; /* consumido por este commit, se cierra abajo pase lo que pase */
   flushes_since_commit = 0;
   uint32_t real_flags = flags;
   int fence_attached = 0;
   if (fence >= 0 && in_fence_prop_id >= 0) {
      int rc = drmModeAtomicAddProperty(req, in_fence_plane_id, (uint32_t)in_fence_prop_id, (uint64_t)fence);
      if (rc >= 0) {
         real_flags |= T220_DRM_MODE_ATOMIC_NONBLOCK;
         fence_attached = 1;
      }
      tlog("atomic_commit fence_fd=%d add_rc=%d flags_in=0x%x flags_out=0x%x n_flushes_desde_ultimo_commit=%d",
           fence, rc, flags, real_flags, n_flushes);
   } else {
      tlog("atomic_commit sin_valla_o_sin_prop fence_fd=%d prop_id=%d n_flushes_desde_ultimo_commit=%d",
           fence, in_fence_prop_id, n_flushes);
   }
   if (fence >= 0 && !fence_attached) {
      long started = now_us();
      int waited = wait_fallback_fence(fence);
      tlog("atomic_commit fallback_wait ret=%d dt_us=%ld", waited, now_us() - started);
      close(fence);
      fence = -1;
      degrade_once("no se pudo adjuntar IN_FENCE_FD (wait=%d)", waited);
      if (waited < 0) {
         errno = -waited;
         return waited;
      }
   }
   long t0 = now_us();
   int ret = r ? r(fd, req, real_flags, user_data) : -ENOSYS;
   tlog("atomic_commit_result ret=%d dt_us=%ld", ret, now_us() - t0);
   if (ret != 0 && fence >= 0) {
      if (ret == -EBUSY) {
         __sync_fetch_and_add(&ebusy_count, 1);
         tlog("EBUSY count=%d (commit con valla+NONBLOCK rechazado por el kernel)", ebusy_count);
      }
      /* el commit donde nosotros metimos la valla fallo. No hay forma barata de saber si fue
       * por nuestra culpa (p.ej. EBUSY por el NONBLOCK que forzamos) o por otra cosa, pero no
       * vale la pena seguir arriesgando cuadros perdidos: degradar el resto del proceso. Queda
       * contado aparte (ebusy_count) para que Corvis pueda revisar en la traza si conviene
       * relajar esto a "N EBUSY seguidos" en vez de 1 solo -- hoy se deja el mas conservador
       * (punto 6 de la tarea: ante cualquier error, con un solo aviso). */
      degrade_once("drmModeAtomicCommit fallo con valla adjunta (ret=%d, errno=%d, ebusy_count=%d)",
                   ret, errno, ebusy_count);
   }
   if (fence >= 0)
      close(fence); /* el kernel toma su propia referencia via sync_file_get_fence */
   return ret;
}
