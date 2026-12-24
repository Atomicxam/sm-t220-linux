// SPDX-License-Identifier: MIT
/*
 * t220_dma36: la GPU (GE8320, bus físico de 36 bits) queda con máscara DMA de 32 bits y rechaza
 * dma-buf cuya memoria caiga sobre 4 GB ("Cannot do DMA to address 0x10d534000"). Esta tablet
 * tiene RAM hasta 0x13fffefff. Sube SOLO la máscara streaming (importaciones), no la coherente.
 * Al descargar repone el valor anterior.
 */
#include <linux/module.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/dma-mapping.h>

static struct device *dev;
static u64 antes;

static int __init dma36_init(void)
{
	int ret;

	dev = bus_find_device_by_name(&platform_bus_type, NULL, "13000000.mfg_doma");
	if (!dev)
		return -ENODEV;
	if (!dev->dma_mask) {
		put_device(dev);
		return -EINVAL;
	}
	antes = *dev->dma_mask;
	ret = dma_set_mask(dev, DMA_BIT_MASK(36));
	dev_info(dev, "t220_dma36: mascara %llx -> %llx (ret %d, bus %llx, coherente %llx)\n",
		 antes, *dev->dma_mask, ret, (u64)dev->bus_dma_mask, dev->coherent_dma_mask);
	if (ret)
		put_device(dev);
	return ret;
}

static void __exit dma36_exit(void)
{
	*dev->dma_mask = antes;
	put_device(dev);
}

module_init(dma36_init);
module_exit(dma36_exit);
MODULE_LICENSE("Dual MIT/GPL");
MODULE_DESCRIPTION("SM-T220: mascara DMA de 36 bits para la GPU");
