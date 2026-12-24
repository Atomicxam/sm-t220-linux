# t220_dma36
Sube a 36 bits la máscara DMA de la GPU (13000000.mfg_doma). Sin esto, importar un dma-buf con páginas sobre 4 GB
falla con "Cannot do DMA to address ..." y la sesión con GPU se cae al azar según dónde quede la memoria de pantalla.

Prueba del 24-dic-2026 con `dmabuf_probe` (25 por tanda): sin módulo 25/25 y 16/25; con módulo 25/25 y 25/25.
Instalación: `/lib/modules/$(uname -r)/extra/t220/`, `depmod -a` y la línea `t220_dma36` en `/etc/modules`.
