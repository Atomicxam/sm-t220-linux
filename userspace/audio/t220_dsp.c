// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * t220_dsp - proceso de audio para los parlantes de la Galaxy Tab A7 Lite (LADSPA).
 *
 * En Android el sonido pasa por Dolby y por un compresor multibanda de MediaTek; en
 * Linux salia crudo. Esto no copia ese codigo: es un proceso propio, ajustado
 * comparando grabaciones de la misma cancion en los dos sistemas.
 *
 *  1. pasaaltos en 170 Hz: mas abajo este parlante casi no suena; solo gasta recorrido
 *     y tapa los detalles.
 *  2. ecualizacion para que el conjunto proceso + parlante quede como Android con Dolby,
 *     medida grabando la misma cancion en los dos sistemas.
 *  3. compresion muy leve: mas que eso aplasta los golpes.
 *  4. algo mas de ancho estereo sobre 400 Hz.
 *  5. graves virtuales opcionales (armonicos de 35-160 Hz), apagados por defecto.
 *  6. limitador con anticipacion: nunca pasa de -0,5 dBFS, asi que no recorta.
 *
 * gcc -O3 -ffast-math -fPIC -shared -o t220_dsp.so t220_dsp.c -lm
 */
#include <ladspa.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { IN_L, IN_R, OUT_L, OUT_R, BODY, VBASS, WIDTH, GAIN, NPORTS };

typedef struct { float b0, b1, b2, a1, a2; } Coef;
typedef struct { float z1, z2; } State;

#define LOOK_MAX 1024

typedef struct {
	LADSPA_Data *port[NPORTS];
	float fs, last_body;
	Coef lp160, hp35, hp95, lp470, hp, hp2, body, mud, pres, harsh, xlp, xhp, wide;
	State s_lp[2], s_hp35, s_hb[2], s_lb[2];
	State s_hp[2], s_hp2[2], s_body[2], s_mud[2], s_pres[2], s_harsh[2], s_xl[2][2], s_xh[2][2], s_w;
	float env_vb, env_lo, env_hi;
	float a_vb, r_vb, a_c, r_c, r_lim;
	float dl[2][LOOK_MAX], pk[LOOK_MAX], lim, g_ramp;
	int pos, look, hold;
} Dsp;

static inline float run(const Coef *c, State *s, float x)
{
	float y = c->b0 * x + s->z1;

	s->z1 = c->b1 * x - c->a1 * y + s->z2;
	s->z2 = c->b2 * x - c->a2 * y;
	return y;
}

static Coef norm(double b0, double b1, double b2, double a0, double a1, double a2)
{
	return (Coef){ b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
}

static Coef lowpass(double fs, double f, double q)
{
	double w = 2 * M_PI * f / fs, c = cos(w), al = sin(w) / (2 * q);

	return norm((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
}

static Coef highpass(double fs, double f, double q)
{
	double w = 2 * M_PI * f / fs, c = cos(w), al = sin(w) / (2 * q);

	return norm((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
}

static Coef peak(double fs, double f, double q, double db)
{
	double A = pow(10, db / 40), w = 2 * M_PI * f / fs;
	double c = cos(w), al = sin(w) / (2 * q);

	return norm(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
}

static LADSPA_Handle make(const LADSPA_Descriptor *d, unsigned long rate)
{
	Dsp *p = calloc(1, sizeof(*p));
	double fs = rate;

	(void)d;
	if (!p)
		return NULL;
	p->fs = fs;
	p->lp160 = lowpass(fs, 160, 0.707);
	p->hp35 = highpass(fs, 35, 0.707);
	p->hp95 = highpass(fs, 95, 0.707);
	p->lp470 = lowpass(fs, 470, 0.707);
	/* Butterworth de 4.o orden: bajo 170 Hz el parlante no aporta */
	p->hp = highpass(fs, 170, 0.541);
	p->hp2 = highpass(fs, 170, 1.307);
	/* ajustado comparando grabaciones de la misma cancion en Android con Dolby */
	p->mud = peak(fs, 620, 2.0, -6.0);
	p->pres = peak(fs, 1500, 0.7, 2.5);
	p->harsh = peak(fs, 3900, 1.4, -5.5);
	p->xlp = lowpass(fs, 320, 0.707);
	p->xhp = highpass(fs, 320, 0.707);
	p->wide = highpass(fs, 400, 0.6);
	p->last_body = -999;
	p->a_vb = 1 - exp(-1 / (0.004 * fs));
	p->r_vb = 1 - exp(-1 / (0.060 * fs));
	p->a_c = 1 - exp(-1 / (0.008 * fs));
	p->r_c = 1 - exp(-1 / (0.180 * fs));
	p->r_lim = 1 - exp(-1 / (0.090 * fs));
	p->look = (int)(0.004 * fs);
	if (p->look > LOOK_MAX - 1)
		p->look = LOOK_MAX - 1;
	return p;
}

static void start(LADSPA_Handle h)
{
	Dsp *p = h;

	p->lim = 1;
	p->g_ramp = 1;
}

static void wire(LADSPA_Handle h, unsigned long i, LADSPA_Data *d)
{
	((Dsp *)h)->port[i] = d;
}

/* ganancia de compresor: umbral en dBFS, razon, maximo de realce */
static inline float comp_gain(float env, float thr, float slope, float makeup)
{
	float db = 10 * log10f(env + 1e-9f), over = db - thr;

	return makeup - (over > 0 ? over * slope : 0);
}

static void process(LADSPA_Handle h, unsigned long n)
{
	Dsp *p = h;
	const float *il = p->port[IN_L], *ir = p->port[IN_R];
	float *ol = p->port[OUT_L], *or = p->port[OUT_R];
	float body = *p->port[BODY], vb = *p->port[VBASS] / 100;
	float width = *p->port[WIDTH] / 100, gain = powf(10, *p->port[GAIN] / 20);
	float glo = 1, ghi = 1, dlo = 0, dhi = 0;
	const float ceil = 0.944f;
	unsigned long i;
	int c;

	if (body != p->last_body) {
		p->body = peak(p->fs, 290, 0.9, body);
		p->last_body = body;
	}

	for (i = 0; i < n; i++) {
		float x[2] = { il[i] * gain, ir[i] * gain }, lo[2], hi[2];
		float m, e, v, s, k, a, want;

		/* --- graves virtuales, desde el centro --- */
		m = 0.5f * (x[0] + x[1]) + 1e-20f;
		m = run(&p->hp35, &p->s_hp35, m);
		m = run(&p->lp160, &p->s_lp[0], m);
		m = run(&p->lp160, &p->s_lp[1], m);
		a = fabsf(m);
		p->env_vb += (a > p->env_vb ? p->a_vb : p->r_vb) * (a - p->env_vb);
		e = p->env_vb + 1e-5f;
		k = m / e;			/* a nivel constante: el timbre no depende del volumen */
		v = 0.9f * fabsf(k)		/* 2.o armonico */
		  + 0.35f * k * k * k;		/* 3.er armonico */
		v = v / (1 + 0.25f * fabsf(v)) * e;
		v = run(&p->hp95, &p->s_hb[0], v);
		v = run(&p->hp95, &p->s_hb[1], v);
		v = run(&p->lp470, &p->s_lb[0], v);
		v *= vb * 2.2f;

		/* --- ancho estereo solo sobre 400 Hz --- */
		s = 0.5f * (x[0] - x[1]);
		s = run(&p->wide, &p->s_w, s) * width;
		x[0] += s;
		x[1] -= s;

		for (c = 0; c < 2; c++) {
			float y = run(&p->hp2, &p->s_hp2[c],
				      run(&p->hp, &p->s_hp[c], x[c])) + v;

			y = run(&p->body, &p->s_body[c], y);
			y = run(&p->mud, &p->s_mud[c], y);
			y = run(&p->pres, &p->s_pres[c], y);
			y = run(&p->harsh, &p->s_harsh[c], y);
			lo[c] = run(&p->xlp, &p->s_xl[c][1], run(&p->xlp, &p->s_xl[c][0], y));
			hi[c] = run(&p->xhp, &p->s_xh[c][1], run(&p->xhp, &p->s_xh[c][0], y));
		}

		/* --- compresor de dos bandas, enlazado L/R; la ganancia va cada 16 --- */
		a = 0.5f * (lo[0] * lo[0] + lo[1] * lo[1]);
		p->env_lo += (a > p->env_lo ? p->a_c : p->r_c) * (a - p->env_lo);
		a = 0.5f * (hi[0] * hi[0] + hi[1] * hi[1]);
		p->env_hi += (a > p->env_hi ? p->a_c : p->r_c) * (a - p->env_hi);
		if ((i & 15) == 0) {
			float tl = powf(10, comp_gain(p->env_lo, -24, 0.08f, 0.0f) / 20);
			float th = powf(10, comp_gain(p->env_hi, -24, 0.08f, 0.0f) / 20);

			if (i == 0) {
				glo = tl;
				ghi = th;
			}
			dlo = (tl - glo) / 16;
			dhi = (th - ghi) / 16;
		}
		glo += dlo;
		ghi += dhi;

		/* --- limitador con anticipacion --- */
		x[0] = lo[0] * glo + hi[0] * ghi;
		x[1] = lo[1] * glo + hi[1] * ghi;
		a = fmaxf(fabsf(x[0]), fabsf(x[1]));
		want = a > ceil ? ceil / a : 1;
		p->pk[p->pos] = want;
		if (want < p->lim) {
			/* bajar en rampa para llegar justo cuando salga la muestra */
			p->hold = p->look;
		}
		{
			int rd = (p->pos + LOOK_MAX - p->look) % LOOK_MAX;
			float step;

			p->dl[0][p->pos] = x[0];
			p->dl[1][p->pos] = x[1];
			if (want < p->g_ramp || p->hold == p->look)
				p->g_ramp = fminf(p->g_ramp, want);
			if (p->hold > 0) {
				step = 6.0f / p->look;
				p->lim += (p->g_ramp - p->lim) * step;
				p->hold--;
			} else {
				p->g_ramp = 1;
				p->lim += (1 - p->lim) * p->r_lim;
			}
			ol[i] = p->dl[0][rd] * p->lim;
			or[i] = p->dl[1][rd] * p->lim;
			/* red de seguridad: lo poco que se escape se redondea, no se corta */
			for (c = 0; c < 2; c++) {
				float *o = c ? &or[i] : &ol[i], t = fabsf(*o);

				if (t > ceil)
					*o = copysignf(ceil + (0.999f - ceil) *
						tanhf((t - ceil) / (0.999f - ceil)), *o);
			}
			p->pos = (p->pos + 1) % LOOK_MAX;
		}
	}
}

static void finish(LADSPA_Handle h)
{
	free(h);
}

static const char * const names[NPORTS] = {
	"In L", "In R", "Out L", "Out R",
	"Cuerpo (dB)", "Graves virtuales (%)", "Ancho (%)", "Ganancia (dB)"
};

#define A_IN	(LADSPA_PORT_INPUT | LADSPA_PORT_AUDIO)
#define A_OUT	(LADSPA_PORT_OUTPUT | LADSPA_PORT_AUDIO)
#define C_IN	(LADSPA_PORT_INPUT | LADSPA_PORT_CONTROL)
#define RANGE	(LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE)

static const LADSPA_PortDescriptor ports[NPORTS] = {
	A_IN, A_IN, A_OUT, A_OUT, C_IN, C_IN, C_IN, C_IN
};
static const LADSPA_PortRangeHint hints[NPORTS] = {
	{ 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
	{ RANGE | LADSPA_HINT_DEFAULT_MIDDLE, 0, 12 },
	{ RANGE | LADSPA_HINT_DEFAULT_MIDDLE, 0, 200 },
	{ RANGE | LADSPA_HINT_DEFAULT_MIDDLE, 0, 100 },
	{ RANGE | LADSPA_HINT_DEFAULT_0, -12, 12 },
};

static const LADSPA_Descriptor desc = {
	.UniqueID = 7220, .Label = "t220_dsp", .Properties = 0,
	.Name = "Parlantes Galaxy Tab A7 Lite", .Maker = "Corvis / Atomicxam",
	.Copyright = "GPL-2.0-or-later", .PortCount = NPORTS,
	.PortDescriptors = ports, .PortNames = names, .PortRangeHints = hints,
	.instantiate = make, .connect_port = wire, .activate = start,
	.run = process, .cleanup = finish,
};

const LADSPA_Descriptor *ladspa_descriptor(unsigned long i)
{
	return i ? NULL : &desc;
}
