/* t220-gpu-rapida: GPU en su maximo de fabrica (680 MHz) con la pantalla encendida.
 * El gobernador la deja en 400 al empezar un gesto y Phosh se queda en ~12 cuadros/s.
 * La suelta con la pantalla apagada o el chip sobre 75 C (vuelve bajo 68 C) y al salir. */
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static volatile sig_atomic_t fin;
static void sal(int s) { (void)s; fin = 1; }
static int leer(const char *r, char *b, int t)
{
	int f = open(r, O_RDONLY), k = f < 0 ? -1 : (int)read(f, b, t - 1);
	if (f >= 0) close(f);
	if (k < 0) return -1;
	b[k] = 0; b[strcspn(b, "\n")] = 0;
	return k;
}
static void frec(const char *v)
{
	int f = open("/proc/gpufreq/gpufreq_opp_freq", O_WRONLY);
	if (f < 0) return;
	if (write(f, v, strlen(v)) < 0) { /* al soltar con 0 responde EFAULT, pero lo aplica */ }
	close(f);
}
static void busca(const char *patron, const char *vale, const char *cola, char *sal_, size_t t)
{
	glob_t g; char b[64];
	sal_[0] = 0;
	if (!glob(patron, 0, 0, &g)) {
		for (size_t i = 0; i < g.gl_pathc && !sal_[0]; i++)
			if (leer(g.gl_pathv[i], b, sizeof b) >= 0 && (!vale || !strcmp(b, vale)))
				snprintf(sal_, t, "%.*s%s", (int)(strrchr(g.gl_pathv[i], '/') - g.gl_pathv[i]), g.gl_pathv[i], cola);
		globfree(&g);
	}
}
int main(void)
{
	char temp[128], dpms[128], b[64]; int alto = 0, caliente = 0;
	struct sigaction s = { .sa_handler = sal };
	sigaction(SIGTERM, &s, 0); sigaction(SIGINT, &s, 0);
	frec("0");
	while (!fin) {
		busca("/sys/class/thermal/thermal_zone*/type", "mtktscpu", "/temp", temp, sizeof temp);
		busca("/sys/class/drm/card*-DSI-*/dpms", 0, "/dpms", dpms, sizeof dpms);
		if (temp[0] && dpms[0]) break;
		sleep(2);
	}
	while (!fin) {
		int t = leer(temp, b, sizeof b) > 0 ? atoi(b) : 999999; /* sin lectura: no acelerar */
		caliente = t > (caliente ? 68000 : 75000);
		int q = !caliente && leer(dpms, b, sizeof b) > 0 && !strcmp(b, "On");
		if (q != alto) { frec(q ? "680000" : "0"); alto = q; }
		struct timespec z = { q ? 2 : 1, 0 };
		nanosleep(&z, 0);
	}
	frec("0");
	return 0;
}
