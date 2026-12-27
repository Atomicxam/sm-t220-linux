// SPDX-License-Identifier: GPL-2.0
/*
 * t220_hwmon: publica con nombres estandar sensores que el kernel de fabricante ya tiene.
 *  - thermal zone "cpu-thermal": misma lectura que "mtktscpu".
 *  - clase hwmon (CONFIG_HWMON esta apagado) bajo la GPU: temp1_input (sensor TS_MCU3) y
 *    freq1_input (frecuencia elegida para la GPU; no baja a 0 cuando esta dormida).
 *  - mem_info_vram_used/total en la GPU: memoria COMPARTIDA, usada segun pvrsrvkm y total = RAM.
 *  - freq2_input: DDR (la GPU no tiene memoria propia), segun dvfsrc_dump.
 *  - power1_cap_max: consumo maximo de la tabla del fabricante (gpufreq_power_dump).
 *  - power1_average: ESTIMADO = consumo de la tabla a la frecuencia actual x uso. No hay medidor.
 *  - energy_full_design en la bateria: ficha de fabrica (5100 mAh x 3,85 V), no una medicion.
 * Solo lectura; no toca registros ni configuracion del hardware.
 */
#include <linux/module.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/thermal.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/mm.h>

extern unsigned int mt_gpufreq_get_cur_freq(void);	/* kHz */
extern int mt_gpufreq_get_gpu_temp(void);		/* miligrados */

static struct device *gpu, *hw;
static struct class *cls;
static struct thermal_zone_device *cpu_src, *cpu_tz;
static struct power_supply *bat;

static ssize_t name_show(struct device *d, struct device_attribute *a, char *b)
{ return sprintf(b, "powervr\n"); }
static ssize_t temp1_input_show(struct device *d, struct device_attribute *a, char *b)
{
	int t = mt_gpufreq_get_gpu_temp();

	return t <= -40000 || t > 150000 ? -ENODATA : sprintf(b, "%d\n", t);
}
static ssize_t temp1_label_show(struct device *d, struct device_attribute *a, char *b)
{ return sprintf(b, "gpu\n"); }
static ssize_t freq1_input_show(struct device *d, struct device_attribute *a, char *b)
{ return sprintf(b, "%llu\n", (u64)mt_gpufreq_get_cur_freq() * 1000); }

/* Lee un archivo de proc/sysfs a un buffer nuevo; NULL si falla. */
static char *lee(const char *ruta, size_t max)
{
	struct file *f;
	loff_t pos = 0;
	ssize_t n;
	char *buf = kmalloc(max, GFP_KERNEL);

	if (!buf)
		return NULL;
	f = filp_open(ruta, O_RDONLY, 0);
	if (IS_ERR(f)) {
		kfree(buf);
		return NULL;
	}
	n = kernel_read(f, buf, max - 1, &pos);
	filp_close(f, NULL);
	if (n < 0) {
		kfree(buf);
		return NULL;
	}
	buf[n] = 0;
	return buf;
}

static struct { unsigned int khz, mw; } tabla[8];
static int ntabla;

static void lee_tabla(void)
{
	char *b = lee("/proc/gpufreq/gpufreq_power_dump", 2048), *p = b;

	while (p && ntabla < ARRAY_SIZE(tabla) && (p = strstr(p, "freq = "))) {
		char *q = strstr(p, "power = ");

		if (!q || sscanf(p, "freq = %u", &tabla[ntabla].khz) != 1 ||
		    sscanf(q, "power = %u", &tabla[ntabla].mw) != 1)
			break;
		ntabla++;
		p = q;
	}
	kfree(b);
}

static ssize_t freq2_input_show(struct device *d, struct device_attribute *a, char *b)
{
	char *t = lee("/sys/devices/platform/10012000.dvfsrc/10012000.dvfsrc:dvfsrc-debug/dvfsrc_dump", PAGE_SIZE);
	char *p = t ? strstr(t, "DDR ") : NULL;
	unsigned long long khz;
	ssize_t n = -ENODATA;

	if (p && (p = strchr(p, ':')) && sscanf(p + 1, " %llu", &khz) == 1)
		n = sprintf(b, "%llu\n", khz * 1000);
	kfree(t);
	return n;
}
static ssize_t power1_cap_max_show(struct device *d, struct device_attribute *a, char *b)
{ return ntabla ? sprintf(b, "%u\n", tabla[0].mw * 1000) : -ENODATA; }
static ssize_t power1_average_show(struct device *d, struct device_attribute *a, char *b)
{
	unsigned int khz = mt_gpufreq_get_cur_freq(), uso, i;
	char *t = lee("/proc/pvr/status", 8192), *p = t ? strstr(t, "GPU Utilisation:") : NULL;
	ssize_t n = -ENODATA;

	if (p && sscanf(p + 16, " %u", &uso) == 1 && uso <= 100)
		for (i = 0; i < ntabla; i++)
			if (tabla[i].khz == khz)
				n = sprintf(b, "%u\n", tabla[i].mw * uso * 10);
	kfree(t);
	return n;
}
static ssize_t power1_label_show(struct device *d, struct device_attribute *a, char *b)
{ return sprintf(b, "estimado: tabla del fabricante x uso\n"); }
static DEVICE_ATTR_RO(freq2_input);
static DEVICE_ATTR_RO(power1_cap_max);
static DEVICE_ATTR_RO(power1_average);
static DEVICE_ATTR_RO(power1_label);
static DEVICE_ATTR_RO(name);
static DEVICE_ATTR_RO(temp1_input);
static DEVICE_ATTR_RO(temp1_label);
static DEVICE_ATTR_RO(freq1_input);
static struct attribute *hw_attrs[] = {
	&dev_attr_name.attr, &dev_attr_temp1_input.attr,
	&dev_attr_temp1_label.attr, &dev_attr_freq1_input.attr,
	&dev_attr_freq2_input.attr, &dev_attr_power1_cap_max.attr,
	&dev_attr_power1_average.attr, &dev_attr_power1_label.attr, NULL };
ATTRIBUTE_GROUPS(hw);

static ssize_t mem_info_vram_used_show(struct device *d, struct device_attribute *a, char *b)
{
	static const char k[] = "MemoryUsageAllocGPUMemUMA ";
	unsigned long long v;
	struct file *f;
	loff_t pos = 0;
	ssize_t n;
	char *buf, *p;

	buf = kmalloc(4096, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;
	f = filp_open("/proc/pvr/driver_stats", O_RDONLY, 0);
	if (IS_ERR(f)) {
		kfree(buf);
		return PTR_ERR(f);
	}
	n = kernel_read(f, buf, 4095, &pos);
	filp_close(f, NULL);
	if (n < 0) {
		kfree(buf);
		return n;
	}
	buf[n] = 0;
	p = strstr(buf, k);
	n = p && sscanf(p + sizeof(k) - 1, " %llu", &v) == 1 ? sprintf(b, "%llu\n", v) : -ENODATA;
	kfree(buf);
	return n;
}
static ssize_t mem_info_vram_total_show(struct device *d, struct device_attribute *a, char *b)
{ return sprintf(b, "%llu\n", (u64)totalram_pages << PAGE_SHIFT); }
static DEVICE_ATTR_RO(mem_info_vram_used);
static DEVICE_ATTR_RO(mem_info_vram_total);
static struct attribute *vram_attrs[] = {
	&dev_attr_mem_info_vram_used.attr, &dev_attr_mem_info_vram_total.attr, NULL };
static const struct attribute_group vram_group = { .attrs = vram_attrs };

static ssize_t energy_full_design_show(struct device *d, struct device_attribute *a, char *b)
{ return sprintf(b, "19635000\n"); }
static DEVICE_ATTR_RO(energy_full_design);

static int cpu_get_temp(struct thermal_zone_device *tz, int *t)
{ return thermal_zone_get_temp(cpu_src, t); }
static struct thermal_zone_device_ops cpu_ops = { .get_temp = cpu_get_temp };

static void limpia(void)
{
	if (bat) {
		device_remove_file(&bat->dev, &dev_attr_energy_full_design);
		power_supply_put(bat);
	}
	if (cpu_tz)
		thermal_zone_device_unregister(cpu_tz);
	if (hw)
		device_unregister(hw);
	if (cls)
		class_destroy(cls);
	if (gpu) {
		sysfs_remove_group(&gpu->kobj, &vram_group);
		put_device(gpu);
	}
}

static int __init t220_hwmon_init(void)
{
	int rc;

	gpu = bus_find_device_by_name(&platform_bus_type, NULL, "13000000.mfg_doma");
	if (!gpu)
		return -ENODEV;
	rc = sysfs_create_group(&gpu->kobj, &vram_group);
	if (rc) {
		put_device(gpu);
		return rc;
	}
	lee_tabla();
	cls = class_create(THIS_MODULE, "hwmon");
	if (IS_ERR(cls)) {
		rc = PTR_ERR(cls);
		cls = NULL;
		goto mal;
	}
	hw = device_create_with_groups(cls, gpu, MKDEV(0, 0), NULL, hw_groups, "hwmon0");
	if (IS_ERR(hw)) {
		rc = PTR_ERR(hw);
		hw = NULL;
		goto mal;
	}
	cpu_src = thermal_zone_get_zone_by_name("mtktscpu");
	if (!IS_ERR(cpu_src)) {
		cpu_tz = thermal_zone_device_register("cpu-thermal", 0, 0, NULL, &cpu_ops, NULL, 0, 0);
		if (IS_ERR(cpu_tz)) {
			pr_warn("t220_hwmon: sin cpu-thermal (%ld)\n", PTR_ERR(cpu_tz));
			cpu_tz = NULL;
		}
	}
	bat = power_supply_get_by_name("battery");
	if (bat && device_create_file(&bat->dev, &dev_attr_energy_full_design)) {
		power_supply_put(bat);
		bat = NULL;
	}
	pr_info("t220_hwmon: listo (cpu %d, bateria %d)\n", !!cpu_tz, !!bat);
	return 0;
mal:
	limpia();
	return rc;
}
static void __exit t220_hwmon_exit(void) { limpia(); }
module_init(t220_hwmon_init);
module_exit(t220_hwmon_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Atomicxam <80857557+Atomicxam@users.noreply.github.com>");
MODULE_DESCRIPTION("Sensores del SM-T220 con nombres estandar");
