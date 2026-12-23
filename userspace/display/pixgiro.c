/* pixgiro: composición en varios núcleos y giro rápido de 90/270 grados para el renderer pixman de wlroots (phoc).
 * pixman no tiene camino rápido para OVER + rotación y muestrea píxel a píxel. Aquí se gira solo la zona
 * dañada por bloques (NEON) a un búfer y después se compone sin transformación */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pixman.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef __aarch64__
#include <arm_neon.h>
#endif
#define N 1024
struct ent { pixman_image_t *im; int tr, clip; pixman_transform_t t; pixman_box32_t b; pixman_region32_t r; };
static struct ent T[N];
static unsigned long rapidos, lentos;
/* LD_PRELOAD se hereda a toda la sesión: solo actuar dentro de phoc (o en la prueba) */
static int activo;
__attribute__((constructor)) static void inicio(void) {
	const char *n = program_invocation_short_name;
	activo = n && (!strcmp(n, "phoc.real") || !strcmp(n, "phoc") || getenv("PIXGIRO_PRUEBA"));
}
static struct ent *find(pixman_image_t *im, int add) {
	unsigned h = ((uintptr_t)im >> 4) * 2654435761u % N;
	struct ent *hole = NULL;
	for (int i = 0; i < 64; i++) {
		struct ent *e = &T[(h + i) % N];
		if (e->im == im) return e;
		if (!e->im && !hole) hole = e;
	}
	if (!add || !hole) return NULL;
	*hole = (struct ent){ .im = im };
	return hole;
}
#define REAL(n) static __typeof__(n) *real; if (!real) real = (__typeof__(n) *)dlsym(RTLD_NEXT, #n)

pixman_bool_t pixman_image_set_transform(pixman_image_t *im, const pixman_transform_t *t) {
	REAL(pixman_image_set_transform);
	if (!activo) return real(im, t);
	struct ent *e = find(im, t != NULL);
	if (e) { e->tr = t != NULL; if (t) e->t = *t; }
	return real(im, t);
}
pixman_bool_t pixman_image_set_clip_region32(pixman_image_t *im, const pixman_region32_t *r) {
	REAL(pixman_image_set_clip_region32);
	if (!activo) return real(im, r);
	struct ent *e = find(im, r != NULL);
	if (e) {
		if (e->clip) pixman_region32_fini(&e->r);
		e->clip = r != NULL;
		if (r) { pixman_region32_init(&e->r); pixman_region32_copy(&e->r, r); e->b = *pixman_region32_extents(&e->r); }
	}
	return real(im, r);
}
pixman_bool_t pixman_image_unref(pixman_image_t *im) {
	REAL(pixman_image_unref);
	if (!activo) return real(im);
	struct ent *e = im ? find(im, 0) : NULL;
	pixman_bool_t f = real(im);
	if (f && e) { if (e->clip) pixman_region32_fini(&e->r); e->clip = 0; e->im = NULL; }
	return f;
}
/* dst(x,y) = src[ (sx0 + dxy*y) , (sy0 + dyx*x) ] ; dxy, dyx = +-1 */
static void giro(uint32_t *d, int dp, const uint32_t *s, int sp, int w, int h, int sx0, int dxy, int sy0, int dyx) {
	#ifndef B
#define B 32
#endif
#ifndef PF
#define PF 8
#endif
	for (int by = 0; by < h; by += B) for (int bx = 0; bx < w; bx += B) {
		int ye = by + B < h ? by + B : h, xe = bx + B < w ? bx + B : w, y = by;
#ifdef __aarch64__
		for (; y + 4 <= ye; y += 4) {
			int x = bx, c = dxy > 0 ? sx0 + y : sx0 - y - 3;
			for (; x + 4 <= xe; x += 4) {
				uint32x4_t r[4];
				/* el A53 no precarga saltos verticales: pedir antes las filas que siguen */
				if (PF && !((y - by) & 15)) for (int k = 0; k < 4; k++) {
					const uint32_t *q = s + (long)(sy0 + dyx * (x + k + PF)) * sp + c;
					__builtin_prefetch(q);
				}
				for (int k = 0; k < 4; k++) r[k] = vld1q_u32(s + (long)(sy0 + dyx * (x + k)) * sp + c);
				uint32x4x2_t a = vtrnq_u32(r[0], r[1]), b = vtrnq_u32(r[2], r[3]);
				uint32x4_t o[4] = {
					vcombine_u32(vget_low_u32(a.val[0]), vget_low_u32(b.val[0])),
					vcombine_u32(vget_low_u32(a.val[1]), vget_low_u32(b.val[1])),
					vcombine_u32(vget_high_u32(a.val[0]), vget_high_u32(b.val[0])),
					vcombine_u32(vget_high_u32(a.val[1]), vget_high_u32(b.val[1])) };
				for (int k = 0; k < 4; k++) vst1q_u32(d + (long)(y + k) * dp + x, o[dxy > 0 ? k : 3 - k]);
			}
			for (; x < xe; x++) for (int k = 0; k < 4; k++)
				d[(long)(y + k) * dp + x] = s[(long)(sy0 + dyx * x) * sp + sx0 + dxy * (y + k)];
		}
#endif
		for (; y < ye; y++) for (int x = bx; x < xe; x++)
			d[(long)y * dp + x] = s[(long)(sy0 + dyx * x) * sp + sx0 + dxy * y];
	}
}

typedef void (*comp_t)(pixman_op_t, pixman_image_t *, pixman_image_t *, pixman_image_t *, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t);
enum { HILOS = 4, FRANJA = 32 };
static struct trabajo {
	comp_t real; pixman_op_t op; pixman_image_t *src, *mask, *dst; struct ent *c;
	int rot, dxy, dyx, s0, t0, x0, y0, w, h, sx, sy, mx, my;
	int sig; /* próxima franja */
} J;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ir = PTHREAD_COND_INITIALIZER, listo = PTHREAD_COND_INITIALIZER;
static unsigned gen; static int activos, nhilos = -1;

static void trabajar(uint32_t **buf, size_t *cap) {
	pixman_image_t *d = pixman_image_create_bits_no_clear(pixman_image_get_format(J.dst), pixman_image_get_width(J.dst),
		pixman_image_get_height(J.dst), pixman_image_get_data(J.dst), pixman_image_get_stride(J.dst));
	static pixman_bool_t (*clip)(pixman_image_t *, const pixman_region32_t *);
	if (!clip) clip = (__typeof__(clip))dlsym(RTLD_NEXT, "pixman_image_set_clip_region32");
	static pixman_bool_t (*unref)(pixman_image_t *);
	if (!unref) unref = (__typeof__(unref))dlsym(RTLD_NEXT, "pixman_image_unref");
	if (J.c && J.c->clip) clip(d, &J.c->r);
	int p = (J.w + 15) & ~15;
	for (;;) {
		int y = __atomic_fetch_add(&J.sig, FRANJA, __ATOMIC_RELAXED);
		if (y >= J.h) break;
		int h = J.h - y < FRANJA ? J.h - y : FRANJA;
		if (!J.rot) { J.real(J.op, J.src, J.mask, d, J.sx, J.sy + y, J.mx, J.my + y, J.x0, J.y0 + y, J.w, h); continue; }
		size_t need = (size_t)p * FRANJA * 4;
		if (*cap < need) { free(*buf); *buf = NULL; if (posix_memalign((void **)buf, 64, need)) abort(); *cap = need; }
		giro(*buf, p, pixman_image_get_data(J.src), pixman_image_get_stride(J.src) / 4, J.w, h, J.s0 + J.dxy * y, J.dxy, J.t0, J.dyx);
		pixman_image_t *im = pixman_image_create_bits_no_clear(pixman_image_get_format(J.src), J.w, h, *buf, p * 4);
		J.real(J.op, im, J.mask, d, 0, 0, J.mx, J.my + y, J.x0, J.y0 + y, J.w, h);
		unref(im);
	}
	unref(d);
}
static void *hilo(void *a) {
	uint32_t *buf = NULL; size_t cap = 0; unsigned g = 0; (void)a;
	pthread_mutex_lock(&mu);
	for (;;) {
		while (gen == g) pthread_cond_wait(&ir, &mu);
		g = gen; pthread_mutex_unlock(&mu);
		trabajar(&buf, &cap);
		pthread_mutex_lock(&mu);
		if (--activos == 0) pthread_cond_signal(&listo);
	}
	return NULL;
}
static void lanzar(void) {
	static uint32_t *buf; static size_t cap;
	if (nhilos < 0) {
		const char *v = getenv("PIXGIRO_HILOS"); int q = v ? atoi(v) : HILOS; pthread_t t; nhilos = 0;
		for (int i = 1; i < q; i++) if (!pthread_create(&t, NULL, hilo, NULL)) { pthread_detach(t); nhilos++; }
	}
	/* deja calculadas las banderas internas de las imágenes compartidas antes de usarlas en paralelo */
	J.real(J.op, J.src, J.mask, J.dst, 0, 0, 0, 0, 0, 0, 0, 0);
	J.sig = 0;
	if (nhilos && J.w * J.h >= 32768) {
		pthread_mutex_lock(&mu); activos = nhilos; gen++; pthread_cond_broadcast(&ir); pthread_mutex_unlock(&mu);
		trabajar(&buf, &cap);
		pthread_mutex_lock(&mu); while (activos) pthread_cond_wait(&listo, &mu); pthread_mutex_unlock(&mu);
	} else trabajar(&buf, &cap);
}
void pixman_image_composite32(pixman_op_t op, pixman_image_t *src, pixman_image_t *mask, pixman_image_t *dst,
		int32_t sx, int32_t sy, int32_t mx, int32_t my, int32_t dx, int32_t dy, int32_t w, int32_t h) {
	REAL(pixman_image_composite32);
	if (!activo || !pixman_image_get_data(dst) || w <= 0 || h <= 0 || pixman_image_get_data(src) == pixman_image_get_data(dst)) {
		real(op, src, mask, dst, sx, sy, mx, my, dx, dy, w, h);
		return;
	}
	struct ent *e = find(src, 0), *c = find(dst, 0);
	int rot = 0;
	int x0 = dx, y0 = dy, x1 = dx + w, y1 = dy + h, W = pixman_image_get_width(dst), H = pixman_image_get_height(dst);
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > W) x1 = W;
	if (y1 > H) y1 = H;
	if (c && c->clip) {
		if (x0 < c->b.x1) x0 = c->b.x1;
		if (y0 < c->b.y1) y0 = c->b.y1;
		if (x1 > c->b.x2) x1 = c->b.x2;
		if (y1 > c->b.y2) y1 = c->b.y2;
	}
	if (x1 <= x0 || y1 <= y0) return;
	int ox = x0 - dx, oy = y0 - dy;
	J = (struct trabajo){ .real = real, .op = op, .src = src, .mask = mask, .dst = dst, .c = c, .x0 = x0, .y0 = y0,
		.w = x1 - x0, .h = y1 - y0, .sx = sx + ox, .sy = sy + oy, .mx = mx + ox, .my = my + oy };
	if (e && e->tr && op != PIXMAN_OP_SRC) {
		pixman_fixed_t (*m)[3] = e->t.matrix;
		if (!m[0][0] && !m[1][1] && !m[2][0] && !m[2][1] && m[2][2] == pixman_fixed_1 && abs(m[0][1]) == pixman_fixed_1 &&
		    abs(m[1][0]) == pixman_fixed_1 && !pixman_fixed_frac(m[0][2]) && !pixman_fixed_frac(m[1][2]) &&
		    pixman_image_get_data(src) && PIXMAN_FORMAT_BPP(pixman_image_get_format(src)) == 32) {
			J.dxy = m[0][1] > 0 ? 1 : -1; J.dyx = m[1][0] > 0 ? 1 : -1;
			J.s0 = pixman_fixed_to_int(m[0][2]) + (J.dxy > 0 ? J.sy : -J.sy - 1);
			J.t0 = pixman_fixed_to_int(m[1][2]) + (J.dyx > 0 ? J.sx : -J.sx - 1);
			int s1 = J.s0 + J.dxy * (J.h - 1), t1 = J.t0 + J.dyx * (J.w - 1), IW = pixman_image_get_width(src), IH = pixman_image_get_height(src);
			rot = J.s0 >= 0 && s1 >= 0 && J.t0 >= 0 && t1 >= 0 && J.s0 < IW && s1 < IW && J.t0 < IH && t1 < IH;
		}
	}
	J.rot = rot;
	rapidos += rot; lentos += e && e->tr && !rot;
	struct timespec ta; clock_gettime(CLOCK_MONOTONIC, &ta);
	lanzar();
	/* diagnóstico: con /tmp/pixgiro.on se anotan las capas grandes */
	static unsigned nc; static int on;
	if (!(nc++ & 255)) on = access("/tmp/pixgiro.on", F_OK) == 0;
	if (on && J.w * J.h > 60000) {
		struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
		fprintf(stderr, "pixgiro t=%ld.%03ld op=%d rot=%d tr=%d %dx%d+%d+%d src=%dx%d fmt=%08x mask=%d us=%ld\n", (long)t1.tv_sec, t1.tv_nsec / 1000000,
			op, rot, e && e->tr, J.w, J.h, x0, y0, pixman_image_get_width(src), pixman_image_get_height(src), pixman_image_get_format(src), mask != NULL,
			(t1.tv_sec - ta.tv_sec) * 1000000 + (t1.tv_nsec - ta.tv_nsec) / 1000);
	}
}
