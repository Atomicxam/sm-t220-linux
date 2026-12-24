// SPDX-License-Identifier: MIT
/*
 * gpu_busy_percent.c
 *
 * Módulo de kernel FUERA DEL ÁRBOL (no toca ~/t220_kernel ni pvrsrvkm) que
 * agrega un atributo sysfs de solo lectura, "gpu_busy_percent", al
 * dispositivo de plataforma ya existente "13000000.mfg_doma" (el que usa
 * el driver pvrsrvkm en esta tablet).
 *
 * De dónde sale el dato (decisión, con evidencia):
 *   - pvrsrvkm calcula el porcentaje real a partir de un contador de
 *     firmware (RGXFWIF_GPU_UTIL_STATS: ui64GpuStatActive /
 *     ui64GpuStatCumulative, ver services/server/devices/rogue/rgxfwutils.c
 *     y env/linux/pvr_debug.c del DDK 1.13), pero esa función
 *     (psDeviceNode->pfnGetGpuUtilStats) es un puntero interno de la
 *     estructura del dispositivo, NO exportado.
 *   - Se revisó la lista COMPLETA de símbolos que pvrsrvkm exporta
 *     (EXPORT_SYMBOL en services/server/env/linux/module_common.c, 32
 *     símbolos: DC*, PhysHeap*, PVRSRVGetDriverStatus, PVRSRVCheckStatus,
 *     PVRSRVGetErrorString, RGXInitSLC, RGXHWPerf*, OS*Timer): ninguno da
 *     acceso directo al stat de utilización.
 *   - La única fuente de ese dato accesible SIN tocar/exportar nada del
 *     módulo pvrsrvkm es el propio /proc/pvr/status, que ya lo imprime
 *     ("GPU Utilisation: NN%", medido 28-53% bajo carga sostenida). Este
 *     módulo lee ESE archivo desde kernel-space (VFS) y re-expone el
 *     número en sysfs, sin duplicar ni adivinar el cálculo.
 *
 * Limitación conocida (documentada, no resuelta): depende del formato de
 * texto exacto de /proc/pvr/status de este DDK; si pvrsrvkm cambia ese
 * formato, este módulo deja de parsear (se devuelve -ENODATA, no basura).
 *
 * Instalación permanente: ver instalar.sh en este mismo directorio (NO
 * ejecutado todavía; copia el .ko a /lib/modules/$(uname -r)/extra/t220/,
 * corre depmod y lo agrega a /etc/modules para que el runlevel "boot"
 * ya existente (servicio OpenRC "modules") lo cargue solo en cada arranque).
 */

#include <linux/module.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/version.h>

#define TARGET_DEVICE_NAME "13000000.mfg_doma"
#define PVR_STATUS_PATH "/proc/pvr/status"
#define PVR_STATUS_MAX_READ 8192

static struct device *target_dev;

static ssize_t read_pvr_status(char *buf, size_t buflen)
{
	struct file *f;
	loff_t pos = 0;
	ssize_t n;

	f = filp_open(PVR_STATUS_PATH, O_RDONLY, 0);
	if (IS_ERR(f))
		return PTR_ERR(f);

	n = kernel_read(f, buf, buflen - 1, &pos);
	filp_close(f, NULL);

	if (n >= 0)
		buf[n] = '\0';
	return n;
}

static int parse_gpu_utilisation(const char *buf, unsigned int *out)
{
	const char *p = strstr(buf, "GPU Utilisation:");
	unsigned int val;
	int rc;

	if (!p)
		return -ENODATA;

	p += strlen("GPU Utilisation:");
	while (*p == ' ')
		p++;

	rc = kstrtouint(p, 10, &val);
	if (rc != 0) {
		char numbuf[8];
		size_t i = 0;

		while (i < sizeof(numbuf) - 1 && p[i] >= '0' && p[i] <= '9') {
			numbuf[i] = p[i];
			i++;
		}
		numbuf[i] = '\0';
		if (i == 0)
			return -ENODATA;
		rc = kstrtouint(numbuf, 10, &val);
		if (rc != 0)
			return -ENODATA;
	}

	if (val > 100)
		return -ENODATA;

	*out = val;
	return 0;
}

static ssize_t gpu_busy_percent_show(struct device *dev,
				      struct device_attribute *attr,
				      char *page)
{
	char *buf;
	ssize_t n;
	unsigned int pct;
	int rc;

	buf = kmalloc(PVR_STATUS_MAX_READ, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;

	n = read_pvr_status(buf, PVR_STATUS_MAX_READ);
	if (n < 0) {
		kfree(buf);
		return n;
	}

	rc = parse_gpu_utilisation(buf, &pct);
	kfree(buf);
	if (rc != 0)
		return rc;

	return scnprintf(page, PAGE_SIZE, "%u\n", pct);
}

static DEVICE_ATTR_RO(gpu_busy_percent);

static int __init gpu_busy_percent_init(void)
{
	struct device *dev;
	int rc;

	dev = bus_find_device_by_name(&platform_bus_type, NULL,
				       TARGET_DEVICE_NAME);
	if (!dev) {
		pr_err("gpu_busy_percent: no encontre el dispositivo %s\n",
		       TARGET_DEVICE_NAME);
		return -ENODEV;
	}

	rc = device_create_file(dev, &dev_attr_gpu_busy_percent);
	if (rc) {
		pr_err("gpu_busy_percent: device_create_file fallo (%d)\n", rc);
		put_device(dev);
		return rc;
	}

	target_dev = dev;
	pr_info("gpu_busy_percent: /sys/devices/platform/%s/gpu_busy_percent listo (fuente: %s)\n",
		TARGET_DEVICE_NAME, PVR_STATUS_PATH);
	return 0;
}

static void __exit gpu_busy_percent_exit(void)
{
	if (target_dev) {
		device_remove_file(target_dev, &dev_attr_gpu_busy_percent);
		put_device(target_dev);
		target_dev = NULL;
	}
}

module_init(gpu_busy_percent_init);
module_exit(gpu_busy_percent_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Atomicxam <80857557+Atomicxam@users.noreply.github.com>");
MODULE_DESCRIPTION("Expone GPU Utilisation de pvrsrvkm como gpu_busy_percent en 13000000.mfg_doma");
