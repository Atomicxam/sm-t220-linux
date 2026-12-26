// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * t220-sensorproxy - net.hadess.SensorProxy sobre los sensores MTK de la SM-T220.
 *
 * Phosh/GNOME no hablan con los sensores: hablan con iio-sensor-proxy por D-Bus.
 * Este kernel (sensors-1.0 de MediaTek) no expone nada por IIO -- los sensores
 * cuelgan del coprocesador SCP y salen por /dev/m_acc_misc, /dev/m_als_misc y
 * /dev/m_mag_misc, con control por los atributos de /sys/class/sensor. Escribir un
 * driver IIO solo
 * para esto es mucho (este kernel ni siquiera tiene CONFIG_IIO_BUFFER), asi que lo
 * mas simple y robusto es hablar directo la interfaz D-Bus que Phosh ya consume.
 *
 * Compilar:  gcc -O2 -Wall -o t220-sensorproxy t220-sensorproxy.c -lsystemd -lm
 *            (Alpine/OpenRC: -I/usr/include/elogind -lelogind en vez de -lsystemd)
 * Probar:    sudo ./t220-sensorproxy --debug
 *
 * Copyright (c) 2026 Corvis / Atomicxam
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/epoll.h>

#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

/* ------------------------------------------------------------------ */
/* Interfaz del kernel: drivers/misc/mediatek/sensors-1.0              */
/* ------------------------------------------------------------------ */

/* hwmon/include/sensor_event.h */
struct sensor_event {
	int64_t time_stamp;
	int8_t  handle;
	int8_t  flush_action;
	int8_t  status;
	int8_t  reserved;
	int32_t word[6];
} __attribute__((packed));

#define DATA_ACTION	0

/* hwmon/include/hwmsensor.h: ID_BASE + SENSOR_TYPE_x - 1 */
#define ID_ACCELEROMETER	0
#define ID_MAGNETIC		1
#define ID_LIGHT		4

#define SYSFS_CLASS	"/sys/class/sensor"

/* ------------------------------------------------------------------ */

struct mtk_sensor {
	const char	*misc;		/* "m_acc_misc" */
	const char	*prefix;	/* "acc" -> accactive / accbatch */
	int		handle;
	int		fd;
	int		claims;
	sd_event_source	*source;
	int64_t		delay_ns;
};

static struct mtk_sensor sensor_accel = {
	.misc = "m_acc_misc", .prefix = "acc",
	.handle = ID_ACCELEROMETER, .fd = -1, .delay_ns = 100000000, /* 10 Hz */
};
static struct mtk_sensor sensor_light = {
	.misc = "m_als_misc", .prefix = "als",
	.handle = ID_LIGHT, .fd = -1, .delay_ns = 200000000, /* 5 Hz */
};
static struct mtk_sensor sensor_compass = {
	.misc = "m_mag_misc", .prefix = "mag",
	.handle = ID_MAGNETIC, .fd = -1, .delay_ns = 100000000,
};

/* ------------------------------------------------------------------ */
/* Estado publicado                                                    */
/* ------------------------------------------------------------------ */

static const char *orientation = "undefined";
static double light_level;
static double compass_heading = -1.0;

static bool opt_debug;
static bool opt_no_compass;

/*
 * Mapa de ejes: de los ejes del sensor a los que espera iio-sensor-proxy.
 * iio-sensor-proxy considera "normal" (pantalla derecha) cuando el eje Y marca
 * gravedad NEGATIVA. Los sensores MTK de esta tablet, con la tablet derecha,
 * marcan Y positivo, asi que por defecto invertimos Y.
 * Esto HAY QUE CONFIRMARLO en la tablet: --debug imprime los crudos.
 */
static int axis_src[3] = { 0, 1, 2 };	/* de donde sale cada eje de salida */
static int axis_sgn[3] = { 1, -1, 1 };

/*
 * El calculo de iio-sensor-proxy cambia apenas se cruza un umbral fijo: con la
 * tablet justo en ese angulo la pantalla va y viene sin parar. Aca se usa el angulo
 * de la gravedad dentro del plano de la pantalla, con histeresis (hay que pasarse
 * 15 grados de la diagonal para cambiar) y la postura nueva tiene que durar.
 */
#define ROT_TILT_MIN	0.42	/* sen(25 grados): mas plana que eso, no cambia */
#define ROT_LEAVE_DEG	60.0
#define ROT_HOLD_MS	500
#define ROT_LOCK_MS	900	/* descanso tras un giro, mientras dura la animacion */

static const char *orientation_calc(const char *prev, double x, double y, double z,
				    int64_t now_ms)
{
	static const char * const names[4] = {
		"normal", "right-up", "bottom-up", "left-up"
	};
	static double fx, fy, fz;
	static bool primed;
	static int cand = -1;
	static int64_t cand_since, last_change;
	double norm, ang, diff;
	int cur = -1, next, i;

	if (!primed) {
		fx = x; fy = y; fz = z;
		primed = true;
	}
	fx += 0.4 * (x - fx);
	fy += 0.4 * (y - fy);
	fz += 0.4 * (z - fz);

	norm = sqrt(fx * fx + fy * fy + fz * fz);
	if (norm < 1 || hypot(fx, fy) / norm < ROT_TILT_MIN) {
		cand = -1;
		return prev;
	}

	ang = 180.0 * atan2(fx, -fy) / M_PI;		/* 0 = normal, 90 = right-up */
	next = ((int)lround(ang / 90.0) + 4) % 4;

	for (i = 0; i < 4; i++)
		if (!strcmp(prev, names[i]))
			cur = i;
	if (cur < 0)
		return names[next];

	diff = fabs(remainder(ang - cur * 90.0, 360.0));
	if (next == cur || diff < ROT_LEAVE_DEG) {
		cand = -1;
		return prev;
	}
	if (next != cand) {
		cand = next;
		cand_since = now_ms;
		return prev;
	}
	if (now_ms - cand_since < ROT_HOLD_MS || now_ms - last_change < ROT_LOCK_MS)
		return prev;

	cand = -1;
	last_change = now_ms;
	return names[next];
}

/* ------------------------------------------------------------------ */
/* Control por sysfs                                                   */
/* ------------------------------------------------------------------ */

static int sysfs_write(const char *misc, const char *attr, const char *value)
{
	char path[256];
	int fd, len, ret = 0;

	snprintf(path, sizeof(path), "%s/%s/%s", SYSFS_CLASS, misc, attr);
	fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0) {
		fprintf(stderr, "t220-sensorproxy: open %s: %m\n", path);
		return -errno;
	}

	len = strlen(value);
	if (write(fd, value, len) != len) {
		fprintf(stderr, "t220-sensorproxy: write %s <- %s: %m\n", path, value);
		ret = -errno;
	}
	close(fd);

	if (opt_debug)
		fprintf(stderr, "[sysfs] %s <- %s (%d)\n", path, value, ret);

	return ret;
}

static int sensor_set_enabled(struct mtk_sensor *s, bool on)
{
	char buf[96], attr[32];
	int ret;

	/* <prefix>batch espera "<handle>,<flag>,<delay_ns>,<latency_ns>" */
	snprintf(buf, sizeof(buf), "%d,%d,%lld,0",
		 s->handle, on ? 1 : 0, (long long)s->delay_ns);
	snprintf(attr, sizeof(attr), "%sbatch", s->prefix);
	ret = sysfs_write(s->misc, attr, buf);
	if (ret)
		return ret;

	/*
	 * <prefix>active enciende la entrega de datos. La luz (alsps.c) espera
	 * "<handle>,<on>": con un "1" solo no hacia nada y marcaba siempre 0.
	 */
	snprintf(attr, sizeof(attr), "%sactive", s->prefix);
	if (s->handle == ID_LIGHT)
		snprintf(buf, sizeof(buf), "%d,%d", s->handle, on ? 1 : 0);
	else
		snprintf(buf, sizeof(buf), "%d", on ? 1 : 0);
	return sysfs_write(s->misc, attr, buf);
}

/* alsactive, al leerlo, entrega el divisor del valor de luz (100 aqui) */
static double light_div(void)
{
	static double div;
	FILE *f;

	if (div > 0)
		return div;
	f = fopen(SYSFS_CLASS "/m_als_misc/alsactive", "re");
	if (!f || fscanf(f, "%lf", &div) != 1 || div <= 0)
		div = 1;
	if (f)
		fclose(f);
	return div;
}

/* ------------------------------------------------------------------ */
/* Lectura                                                             */
/* ------------------------------------------------------------------ */

static sd_bus *bus;

static double last_acc[3];	/* marco Android, para compensar la inclinacion */

static void emit_changed(const char *path, const char *iface, const char *prop)
{
	if (bus)
		sd_bus_emit_properties_changed(bus, path, iface, prop, NULL);
}

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static int on_accel_data(sd_event_source *src, int fd, uint32_t revents,
			 void *userdata)
{
	struct sensor_event ev;
	const char *next;
	double v[3], raw[3];
	int i;

	while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
		if (ev.flush_action != DATA_ACTION)
			continue;

		raw[0] = ev.word[0];
		raw[1] = ev.word[1];
		raw[2] = ev.word[2];
		memcpy(last_acc, raw, sizeof(last_acc));

		for (i = 0; i < 3; i++)
			v[i] = axis_sgn[i] * raw[axis_src[i]];

		next = orientation_calc(orientation, v[0], v[1], v[2], now_ms());

		if (opt_debug)
			fprintf(stderr,
				"[accel] crudo %6.0f %6.0f %6.0f -> %6.0f %6.0f %6.0f -> %s\n",
				raw[0], raw[1], raw[2], v[0], v[1], v[2], next);

		if (strcmp(next, orientation) != 0) {
			orientation = next;
			printf("orientacion: %s\n", orientation);
			fflush(stdout);
			emit_changed("/net/hadess/SensorProxy",
				     "net.hadess.SensorProxy",
				     "AccelerometerOrientation");
		}
	}

	return 0;
}

static int on_light_data(sd_event_source *src, int fd, uint32_t revents,
			 void *userdata)
{
	struct sensor_event ev;

	while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
		double lux;

		if (ev.flush_action != DATA_ACTION)
			continue;

		lux = ev.word[0] / light_div();
		if (opt_debug)
			fprintf(stderr, "[light] %.2f lux\n", lux);

		if (lux != light_level) {
			light_level = lux;
			emit_changed("/net/hadess/SensorProxy",
				     "net.hadess.SensorProxy", "LightLevel");
		}
	}

	return 0;
}

/*
 * Calibracion de hierro duro: el parlante y la carcasa suman un campo fijo del
 * orden del terrestre. Se juntan muestras en direcciones distintas mientras la
 * brujula esta en uso y se ajusta una esfera por minimos cuadrados; su centro es
 * el sesgo. Se guarda para el proximo arranque.
 */
#define CAL_FILE	"/var/lib/t220-brujula.cal"
#define CAL_MAX		160
#define CAL_STEP	3000.0		/* 3 uT entre muestras */
#define CAL_MIN		25
#define FIELD_MIN	15000.0		/* campo terrestre: ~22 a 65 uT */
#define FIELD_MAX	75000.0

static double cal_pts[CAL_MAX][3];
static int cal_n, cal_next;
static double cal_bias[3];
static bool cal_ok;

static void cal_load(void)
{
	FILE *f = fopen(CAL_FILE, "r");

	if (!f)
		return;
	cal_ok = fscanf(f, "%lf %lf %lf", &cal_bias[0], &cal_bias[1],
			&cal_bias[2]) == 3;
	fclose(f);
}

static bool cal_fit(void)
{
	/* |p|^2 = 2 p.c + k  ->  4 incognitas; en uT para que quede bien escalado */
	double a[4][5] = { { 0 } }, c[4], rad, err = 0, lo[3], hi[3];
	int i, j, k, n;

	for (j = 0; j < 3; j++)
		lo[j] = 1e9, hi[j] = -1e9;

	for (n = 0; n < cal_n; n++) {
		double row[5];

		row[4] = 0;
		for (j = 0; j < 3; j++) {
			double v = cal_pts[n][j] / 1000.0;

			row[j] = 2 * v;
			row[4] += v * v;
			lo[j] = fmin(lo[j], v);
			hi[j] = fmax(hi[j], v);
		}
		row[3] = 1;
		for (i = 0; i < 4; i++)
			for (j = 0; j < 5; j++)
				a[i][j] += row[i] * row[j];
	}

	for (i = 0; i < 4; i++) {		/* Gauss con pivoteo */
		int piv = i;

		for (k = i + 1; k < 4; k++)
			if (fabs(a[k][i]) > fabs(a[piv][i]))
				piv = k;
		if (fabs(a[piv][i]) < 1e-6)
			return false;
		for (j = 0; j < 5; j++) {
			double t = a[i][j];

			a[i][j] = a[piv][j];
			a[piv][j] = t;
		}
		for (k = 0; k < 4; k++) {
			double m;

			if (k == i)
				continue;
			m = a[k][i] / a[i][i];
			for (j = i; j < 5; j++)
				a[k][j] -= m * a[i][j];
		}
	}
	for (i = 0; i < 4; i++)
		c[i] = a[i][4] / a[i][i];

	rad = c[3] + c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
	if (rad <= 0)
		return false;
	rad = sqrt(rad);

	for (n = 0; n < cal_n; n++) {
		double d = 0;

		for (j = 0; j < 3; j++)
			d += pow(cal_pts[n][j] / 1000.0 - c[j], 2);
		err += pow(sqrt(d) - rad, 2);
	}
	err = sqrt(err / cal_n);

	if (opt_debug)
		fprintf(stderr, "[cal] n=%d centro %.1f %.1f %.1f radio %.1f err %.2f uT\n",
			cal_n, c[0], c[1], c[2], rad, err);

	if (rad * 1000 < FIELD_MIN || rad * 1000 > FIELD_MAX || err > rad * 0.12)
		return false;
	/* hay que haber girado en los tres ejes, si no el centro es inventado */
	for (j = 0; j < 3; j++)
		if (hi[j] - lo[j] < rad * 0.8)
			return false;

	for (j = 0; j < 3; j++)
		cal_bias[j] = c[j] * 1000.0;
	return true;
}

static void cal_add(const double *m)
{
	FILE *f;
	int i, j;

	for (i = 0; i < cal_n; i++) {
		double d = 0;

		for (j = 0; j < 3; j++)
			d += pow(cal_pts[i][j] - m[j], 2);
		if (d < CAL_STEP * CAL_STEP)
			return;
	}

	memcpy(cal_pts[cal_next], m, sizeof(cal_pts[0]));
	cal_next = (cal_next + 1) % CAL_MAX;
	if (cal_n < CAL_MAX)
		cal_n++;

	if (cal_n < CAL_MIN || cal_n % 5 || !cal_fit())
		return;

	if (!cal_ok) {
		cal_ok = true;
		emit_changed("/net/hadess/SensorProxy/Compass",
			     "net.hadess.SensorProxy.Compass", "Calibrated");
	}
	f = fopen(CAL_FILE, "w");
	if (f) {
		fprintf(f, "%.1f %.1f %.1f\n", cal_bias[0], cal_bias[1], cal_bias[2]);
		fclose(f);
	}
}

static int on_compass_data(sd_event_source *src, int fd, uint32_t revents,
			   void *userdata)
{
	static double fs, fc;		/* filtro sobre el angulo */
	struct sensor_event ev;

	while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
		double heading, m[3], g[3], ex, ey, ez, ny, na, ne;
		int i;

		if (ev.flush_action != DATA_ACTION)
			continue;

		for (i = 0; i < 3; i++)
			m[i] = ev.word[i];
		cal_add(m);
		for (i = 0; i < 3; i++)
			m[i] -= cal_bias[i];

		memcpy(g, last_acc, sizeof(g));
		na = sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
		if (na < 1000) {	/* aun sin acelerometro: suponer plana */
			g[0] = g[1] = 0;
			g[2] = na = 1;
		}
		for (i = 0; i < 3; i++)
			g[i] /= na;

		/* Este = M x arriba; Norte = arriba x Este (como Android) */
		ex = m[1] * g[2] - m[2] * g[1];
		ey = m[2] * g[0] - m[0] * g[2];
		ez = m[0] * g[1] - m[1] * g[0];
		ne = sqrt(ex * ex + ey * ey + ez * ez);
		if (ne < 1)
			continue;
		ny = g[2] * ex - g[0] * ez;

		fs = 0.7 * fs + 0.3 * ey / ne;
		fc = 0.7 * fc + 0.3 * ny / ne;
		heading = 180.0 * atan2(fs, fc) / M_PI;
		if (heading < 0)
			heading += 360.0;

		if (opt_debug)
			fprintf(stderr, "[compass] %6d %6d %6d -> %.0f\n",
				ev.word[0], ev.word[1], ev.word[2], heading);

		if (fabs(heading - compass_heading) >= 0.5) {
			compass_heading = heading;
			emit_changed("/net/hadess/SensorProxy/Compass",
				     "net.hadess.SensorProxy.Compass",
				     "CompassHeading");
		}
	}

	return 0;
}

static sd_event *event;

static int sensor_claim(struct mtk_sensor *s,
			sd_event_io_handler_t handler)
{
	char path[64];
	int ret;

	if (s->claims++ > 0)
		return 0;

	snprintf(path, sizeof(path), "/dev/%s", s->misc);
	s->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (s->fd < 0) {
		fprintf(stderr, "t220-sensorproxy: open %s: %m\n", path);
		s->claims = 0;
		return -errno;
	}

	ret = sensor_set_enabled(s, true);
	if (ret) {
		close(s->fd);
		s->fd = -1;
		s->claims = 0;
		return ret;
	}

	ret = sd_event_add_io(event, &s->source, s->fd, EPOLLIN, handler, s);
	if (ret < 0) {
		sensor_set_enabled(s, false);
		close(s->fd);
		s->fd = -1;
		s->claims = 0;
		return ret;
	}

	fprintf(stderr, "t220-sensorproxy: %s encendido\n", s->misc);
	return 0;
}

static void sensor_release(struct mtk_sensor *s)
{
	if (s->claims == 0)
		return;
	if (--s->claims > 0)
		return;

	if (s->source) {
		sd_event_source_unref(s->source);
		s->source = NULL;
	}
	sensor_set_enabled(s, false);
	if (s->fd >= 0) {
		close(s->fd);
		s->fd = -1;
	}
	fprintf(stderr, "t220-sensorproxy: %s apagado\n", s->misc);
}

/* ------------------------------------------------------------------ */
/* D-Bus                                                               */
/* ------------------------------------------------------------------ */

static int method_claim_accel(sd_bus_message *m, void *u, sd_bus_error *e)
{
	int ret = sensor_claim(&sensor_accel, on_accel_data);

	if (ret < 0)
		return sd_bus_error_set_errno(e, -ret);
	return sd_bus_reply_method_return(m, "");
}

static int method_release_accel(sd_bus_message *m, void *u, sd_bus_error *e)
{
	sensor_release(&sensor_accel);
	return sd_bus_reply_method_return(m, "");
}

static int method_claim_light(sd_bus_message *m, void *u, sd_bus_error *e)
{
	int ret = sensor_claim(&sensor_light, on_light_data);

	if (ret < 0)
		return sd_bus_error_set_errno(e, -ret);
	return sd_bus_reply_method_return(m, "");
}

static int method_release_light(sd_bus_message *m, void *u, sd_bus_error *e)
{
	sensor_release(&sensor_light);
	return sd_bus_reply_method_return(m, "");
}

static int method_claim_proximity(sd_bus_message *m, void *u, sd_bus_error *e)
{
	/* La T220 no tiene sensor de proximidad util: aceptamos y no hacemos nada. */
	return sd_bus_reply_method_return(m, "");
}

static int method_claim_compass(sd_bus_message *m, void *u, sd_bus_error *e)
{
	int ret;

	if (opt_no_compass)
		return sd_bus_reply_method_return(m, "");

	ret = sensor_claim(&sensor_compass, on_compass_data);
	if (ret < 0)
		return sd_bus_error_set_errno(e, -ret);
	sensor_claim(&sensor_accel, on_accel_data);	/* para la inclinacion */
	return sd_bus_reply_method_return(m, "");
}

static int method_release_compass(sd_bus_message *m, void *u, sd_bus_error *e)
{
	if (!opt_no_compass && sensor_compass.claims) {
		sensor_release(&sensor_compass);
		sensor_release(&sensor_accel);
	}
	return sd_bus_reply_method_return(m, "");
}

static int prop_get(sd_bus *b, const char *path, const char *iface,
		    const char *prop, sd_bus_message *reply,
		    void *userdata, sd_bus_error *e)
{
	if (!strcmp(prop, "HasAccelerometer"))
		return sd_bus_message_append(reply, "b", 1);
	if (!strcmp(prop, "AccelerometerOrientation"))
		return sd_bus_message_append(reply, "s", orientation);
	if (!strcmp(prop, "HasAmbientLight"))
		return sd_bus_message_append(reply, "b", 1);
	if (!strcmp(prop, "LightLevelUnit"))
		return sd_bus_message_append(reply, "s", "lux");
	if (!strcmp(prop, "LightLevel"))
		return sd_bus_message_append(reply, "d", light_level);
	if (!strcmp(prop, "HasProximity"))
		return sd_bus_message_append(reply, "b", 0);
	if (!strcmp(prop, "ProximityNear"))
		return sd_bus_message_append(reply, "b", 0);
	if (!strcmp(prop, "HasCompass"))
		return sd_bus_message_append(reply, "b", opt_no_compass ? 0 : 1);
	if (!strcmp(prop, "Calibrated"))
		return sd_bus_message_append(reply, "b", cal_ok);
	if (!strcmp(prop, "CompassHeading"))
		return sd_bus_message_append(reply, "d", compass_heading);

	return -EINVAL;
}

static const sd_bus_vtable proxy_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("ClaimAccelerometer", "", "", method_claim_accel,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseAccelerometer", "", "", method_release_accel,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ClaimLight", "", "", method_claim_light,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseLight", "", "", method_release_light,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ClaimProximity", "", "", method_claim_proximity,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseProximity", "", "", method_claim_proximity,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_PROPERTY("HasAccelerometer", "b", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("AccelerometerOrientation", "s", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("HasAmbientLight", "b", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("LightLevelUnit", "s", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("LightLevel", "d", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("HasProximity", "b", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("ProximityNear", "b", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_VTABLE_END
};

static const sd_bus_vtable compass_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("ClaimCompass", "", "", method_claim_compass,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseCompass", "", "", method_release_compass,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_PROPERTY("HasCompass", "b", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("CompassHeading", "d", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("Calibrated", "b", prop_get, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_VTABLE_END
};

/* ------------------------------------------------------------------ */

static int parse_axis_map(const char *spec)
{
	char buf[64], *tok, *save;
	int i = 0;

	snprintf(buf, sizeof(buf), "%s", spec);
	for (tok = strtok_r(buf, ",", &save); tok && i < 3;
	     tok = strtok_r(NULL, ",", &save), i++) {
		int sgn = 1;

		if (*tok == '-') {
			sgn = -1;
			tok++;
		} else if (*tok == '+') {
			tok++;
		}

		if (*tok < 'x' || *tok > 'z')
			return -1;

		axis_src[i] = *tok - 'x';
		axis_sgn[i] = sgn;
	}

	return i == 3 ? 0 : -1;
}

static void usage(void)
{
	printf(
"Uso: t220-sensorproxy [opciones]\n"
"  --debug            imprime las lecturas crudas y no se desconecta\n"
"  --axes=ESPEC       mapa de ejes, por defecto \"x,-y,z\"\n"
"                     (de los ejes del sensor a los de iio-sensor-proxy)\n"
"  --accel-hz=N       frecuencia del acelerometro (por defecto 10)\n"
"  --no-compass       no ofrecer brujula\n"
"  --help\n");
}

int main(int argc, char **argv)
{
	static const struct option opts[] = {
		{ "debug",      no_argument,       NULL, 'd' },
		{ "axes",       required_argument, NULL, 'a' },
		{ "accel-hz",   required_argument, NULL, 'f' },
		{ "no-compass", no_argument,       NULL, 'c' },
		{ "help",       no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int c, ret;

	while ((c = getopt_long(argc, argv, "", opts, NULL)) != -1) {
		switch (c) {
		case 'd':
			opt_debug = true;
			break;
		case 'a':
			if (parse_axis_map(optarg)) {
				fprintf(stderr, "mapa de ejes invalido: %s\n", optarg);
				return 1;
			}
			break;
		case 'f': {
			int hz = atoi(optarg);

			if (hz < 1 || hz > 200) {
				fprintf(stderr, "frecuencia fuera de rango\n");
				return 1;
			}
			sensor_accel.delay_ns = 1000000000LL / hz;
			break;
		}
		case 'c':
			opt_no_compass = true;
			break;
		case 'h':
			usage();
			return 0;
		default:
			usage();
			return 1;
		}
	}

	cal_load();

	ret = sd_event_default(&event);
	if (ret < 0) {
		fprintf(stderr, "sd_event_default: %s\n", strerror(-ret));
		return 1;
	}

	ret = sd_bus_open_system(&bus);
	if (ret < 0) {
		fprintf(stderr, "sd_bus_open_system: %s\n", strerror(-ret));
		return 1;
	}

	ret = sd_bus_add_object_vtable(bus, NULL, "/net/hadess/SensorProxy",
				       "net.hadess.SensorProxy", proxy_vtable, NULL);
	if (ret < 0) {
		fprintf(stderr, "add_object_vtable: %s\n", strerror(-ret));
		return 1;
	}

	ret = sd_bus_add_object_vtable(bus, NULL, "/net/hadess/SensorProxy/Compass",
				       "net.hadess.SensorProxy.Compass",
				       compass_vtable, NULL);
	if (ret < 0) {
		fprintf(stderr, "add_object_vtable compass: %s\n", strerror(-ret));
		return 1;
	}

	ret = sd_bus_request_name(bus, "net.hadess.SensorProxy", 0);
	if (ret < 0) {
		fprintf(stderr, "no pude tomar net.hadess.SensorProxy: %s\n"
			"(iio-sensor-proxy debe estar apagado/enmascarado)\n",
			strerror(-ret));
		return 1;
	}

	ret = sd_bus_attach_event(bus, event, 0);
	if (ret < 0) {
		fprintf(stderr, "sd_bus_attach_event: %s\n", strerror(-ret));
		return 1;
	}

	if (opt_debug) {
		/* En modo depuracion encendemos todo solos, sin esperar a Phosh. */
		sensor_claim(&sensor_accel, on_accel_data);
		sensor_claim(&sensor_light, on_light_data);
		if (!opt_no_compass)
			sensor_claim(&sensor_compass, on_compass_data);
	}

	fprintf(stderr, "t220-sensorproxy: en net.hadess.SensorProxy\n");

	ret = sd_event_loop(event);
	if (ret < 0)
		fprintf(stderr, "sd_event_loop: %s\n", strerror(-ret));

	sensor_release(&sensor_accel);
	sensor_release(&sensor_light);
	sensor_release(&sensor_compass);

	return ret < 0 ? 1 : 0;
}
