# Memoria de GPU y DEVICE LOST en la T220 (26-dic-2026, 11:47-12:42)

**Resultado: corregido e instalado (driver m11).** Organic Maps nativo con Chile_Central aguanta 160 s de arrastre y zoom en la pantalla real, 3 veces, sin DEVICE LOST y con la memoria estable. Eran dos errores del driver Vulkan, no de zink ni del firmware.

## Causa
**1. Búfer SPM repetido (probado).** `pvr_spm.c` guarda un solo búfer temporal y lo comparte entre renders. Un cambio nuestro (9fd1a20) soltaba uno de más de 16 MB si el render siguiente pedía menos de un cuarto. Los renders ya grabados lo seguían reteniendo, así que soltarlo no liberaba nada. Organic Maps alterna 32 -> 4 -> 9 -> 32 MB: 32 reservas de 32 MB en menos de 1 s. Con el arreglo, 1.

**2. Carrera en las vallas (error y pila capturados; la carrera se dedujo leyendo el código y la respalda el resultado del arreglo).** Dos hilos esperan la misma valla; el primero en verla lista cierra el descriptor y el otro queda mirando uno cerrado. El driver lo traduce a `VK_ERROR_DEVICE_LOST`. Desde ahí la memoria crece sin freno (2.626 bloques de 128 KB hasta el corte); que sea porque zink deja de reciclar es hipótesis.

**Orden:** la GPU no se cuelga. El contador HWR quedó en 28 en todas las pruebas, y el último cuelgue registrado fue a las ~10:49, de gnome-shell, antes de las caídas de las 11:41-11:43. DEVICE LOST ocurrió con ~1,3 GB libres: no lo causa la falta de memoria.

## Evidencia
```
pvr_bo_alloc: size=33554432 caller_off=0x7dbb18   (32 veces; símbolo: pvr_spm_scratch_buffer_get_buffer)
VKERR code=-4 ../src/imagination/vulkan/winsys/pvrsrvkm/pvr_srv_sync.c:145
#2 pvr_srv_sync_wait_many  #3 vk_sync_wait  #4 vk_sync_timeline_wait  #5 vk_common_WaitSemaphores
MESA: error: zink: DEVICE LOST!
MESA: error: ZINK: vkQueueSubmit failed (VK_ERROR_DEVICE_LOST)
```
| Prueba (corte a 900 MB) | Mapa | Resultado |
|---|---|---|
| m9 (el instalado antes) | 261222 | GPU 409 -> 1103 MB en ~1 s; la app aborta por el formato del mapa |
| m10 (solo arreglo 1) | 261222 | 1 búfer de 32 MB, pero DEVICE LOST y corte |
| m11 (los dos) | 250829 | 160 s bien, disponible ~1.310-1.360 MB |
| m9, control | 250829 | DEVICE LOST y corte en segundos |
| m11 instalado, 2 pasadas | 250829 | 160 s bien; disponible 1.236-1.245 y 1.200-1.221 MB |

**Fluidez, mismos gestos:** nativo por GPU 11,8 y 12,8 cuadros/s (48 gestos cada una); Flatpak por CPU 8,7 (16 gestos). El Flatpak usa otra versión y otro mapa.

## Instalado y cómo volver
- `/opt/t220-gpu/libvulkan_powervr_mesa.so` = m11, md5 `af1af7fa901668020963d30680ba2e10`. Lo usan GNOME y Phosh.
- Anterior (m9): `/opt/t220-gpu/antes-m11-26dic.so`, md5 `e036fe3f86a7f3487f5bb3650018e414`.
- **Volver:** `cd /opt/t220-gpu && cp antes-m11-26dic.so .v.so && mv .v.so libvulkan_powervr_mesa.so`, y reingresar.
- Fuente: PC de compilación `~/t220_gpu_c/caida-img-pvr`, rama `mejoras`, commits 4562e72 y fff460b (sin push). Parches en `memoria-gpu/`.
- **Organic Maps nativo quedó instalado** en /mnt/gnome (con gflags, pugixml y qt6-qtpositioning; no actualizó nada). Quitarlo: `apk --root /mnt/gnome del organicmaps` y borrar `~/.local/share/OMaps` y `~/.config/OMaps` de user. Lista previa de paquetes: tablet `/root/mem-gpu-26dic/`.

## Comprobado con m11
- `valida.sh` contra m9: 360 escenas idénticas, 0 píxeles malos en las ráfagas.
- Con foto real y md5 de m11 en el proceso: GNOME (escritorio, vista, cajón, panel), Mapas, Calculadora, Archivos y Organic Maps.
- La pantalla de entrada se ve bien, pero su compositor no tenía cargado este driver al mirarlo: no cuenta como prueba de m11.

## Ojo
- **El mapa del Flatpak (261222) no sirve en la app nativa:** aborta con `CHECK(Version::V0 <= m_version && m_version <= Version::Latest)`. Se bajó el 250829 de cdn.organicmaps.app. No copiar el del Flatpak encima.
- Para probar se cerró la sesión GNOME que estaba abierta (sin ventanas ni toques). La tablet quedó en la pantalla de entrada. El Organic Maps Flatpak de las 11:44 se cerró solo o lo cerró alguien (salida normal, código 0) antes de que lo tocara.

## Falta
- Sesión Phosh completa y uso largo con m11: sin probar.
- Los 28 cuelgues de GPU de hoy (gnome-shell y otros dos procesos): causa sin revisar, no son de esto.
- Organic Maps nativo ocupa ~420 MB de GPU estando estable; hay 13 bloques de 32 MB que no se analizaron.
- En una pasada la foto final salió con el mapa vacío. Probablemente se salió de la zona descargada; en la siguiente se veía bien al final y al volver al GPS.
- Al pasar los Flatpak a la GPU esto no ayuda: siguen sin poder cargar este driver (musl/glibc).

## Repetir
Tablet: `sh /tmp/cg/ini.sh NOMBRE SEG A=1` (abre, centra en el GPS y corta a 900 MB), `sh /tmp/cg/med.sh 150`, `sh /tmp/cg/resumen.sh NOMBRE`. Copias en `memoria-gpu/`. Cerrar antes el cajón de apps: si no, los arrastres mueven los escritorios.
