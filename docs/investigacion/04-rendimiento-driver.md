# GPU SM-T220, segunda tanda (26-dic-2026, 17:05-18:18)

**Resultado:** objetivo 1 logrado e instalado (driver **m14**). El chip ya solo carga y guarda las baldosas donde se dibuja. De paso se corrigió un cuelgue de GPU que ya existía. El objetivo 2 (uniforms) no se tocó.

## Antes y después
GNOME en pantalla real, cliente fijo a ~57 cuadros/s, sesiones alternadas (2 por caso, mismo binario con el salto apagado y prendido):

| ocupación de GPU | antes | ahora |
|---|---|---|
| cambia una zona de 100x100 | 22,7 y 23,0 % | **5,6 y 5,6 %** |
| cambia una ventana de 800x600 | 40,3 y 40,0 % | **33,9 y 33,9 %** |

El binario final, ya instalado, dio 5 y 33 % (una pasada).

| glmark2-es2 en ventana 800x600 | m12 (2 rondas) | m13 (2 rondas) | m14 instalado (1) |
|---|---|---|---|
| build | 234, 237 | 266, 268 | 270 |
| texture | 272, 275 | 300, 299 | 322 |
| shading | 182, 180 | 214, 214 | 218 |
| bump | 290, 291 | 306, 315 | 324 |
| desktop (desenfoque) | 60, 61 | **89, 89** | 89 |
| score | 206, 207 | **234, 236** | 243 |

Fuera de pantalla, redibujar 200x200 de 800x1340: **2,76 -> 0,84 ms**. Pantalla completa: 2,03 -> 1,91 ms.

**No mejora:** los gestos (panel, vista de actividades) quedan igual; ya se sabía que ahí limita el hilo principal de gnome-shell.

## Qué hacía GNOME en cada cuadro (probado con registro del driver dentro de gnome-shell)
Un render de 800x1340 por cuadro, con LOAD, sin profundidad y zona de render completa. mutter ya dibujaba solo lo dañado; el chip cargaba y guardaba igual la pantalla entera.

## Causa (probada)
`process_empty_tiles=0` sí funciona. No servía porque nuestro driver agrega a cada render un objeto invisible **a pantalla completa** (evita que el firmware se cuelgue sin triángulos). Con él ninguna baldosa queda vacía. Esto corrige lo anotado como "descartado, causa no encontrada" en OPENGL-26dic.md.

## Qué cambió (rama `mejoras` en PC de compilación, sin push; parches en `gpu2/`)
1. **7f520dd:** si todos los colores se cargan y se guardan, el objeto invisible se limita a la primera baldosa y las vacías se saltan. Excluidos: clear, MSAA, capas, resolves, profundidad que se guarda, renders partidos.
2. **8340c9d:** cuelgue con profundidad en superficies de hasta 16 px de ancho o alto. El driver le pedía al chip 32 px y solo había 16 reservados. Ya pasaba en m12: ~50 reinicios de GPU cada 60 corridas de la escena que lo provoca. Ahora 0. Píxeles malos contra CPU: 14-27 % -> 0,5-0,8 %.

## Validación
- 400 escenas al azar con redibujos parciales (`gpu2/rec.c`): m14 idéntico a m12. Con geometría pesada, 16 de 16 iguales (no comprobé que llegara a rebalsar el buffer).
- `valida.sh`: 360 de 360 idénticas, ráfagas con 0 píxeles malos.
- Pantalla real con m13: 550 fotos durante gestos, 0 con negro. Tras decenas de redibujos parciales, la foto coincide píxel a píxel con la del redibujo completo, salvo el cursor que parpadea.
- Pantalla real con m14: Archivos, Relojes, Organic Maps, glmark2 y pantalla de entrada bien (`gpu2/fotos-m14.png`). Phosh se vio con m13 (bloqueo, panel, teclado de clave), no con m14.
- El contador HWR subió de 28 a 1120 **por mis pruebas del cuelgue angosto**, no por uso normal. Desde ahora, 1120 es la base.
- `ubo.c` no corrió esta vez (no abrió contexto); los parches no tocan shaders.

## Volver atrás
En `/opt/t220-gpu`, y reingresar a la sesión después:
- a m12 (antes de hoy a las 17:00): `cp antes-m13-26dic.so .v.so && mv .v.so libvulkan_powervr_mesa.so` (md5 85a5d3bc3565a35e0cc76929e7087376)
- a m13 (solo el cambio 1): lo mismo con `antes-m14-26dic.so` (md5 6a211544772b9847fbeb4a40556ccb4a)
- Instalado: m14, md5 b7b727d407941fe8357078a281819678

## Qué aportaron los modelos externos
- **Gemini (agy), 3 consultas: decisivo.** Señaló el objeto invisible (yo iba por achicar el render, más complejo y parcial). Revisó el parche sin hallar fallos nuevos. Explicó el cuelgue angosto con cuentas que calzan con lo medido y propuso los dos arreglos que comparé.
- **Grok, 2 consultas:** llegó por separado a la misma causa del objeto invisible. La revisión del parche no la terminó.
- Todo se verificó en el código y en la tablet. Ningún parche suyo se copió.
- **Sin verificar, de Gemini:** `pvr_arch_hw_pass.c:2630` miraría `stencil_store_op` en vez de `store_op` para los colores. Afectaría renders clásicos con rebalse; es anterior a hoy.

## Falta
1. Uso largo, dedo real, juegos y Phosh desbloqueado con m14.
2. Precargar uniforms constantes (objetivo 2).
3. Saltar también cuando se guarda la profundidad; hoy queda excluido por prudencia.
4. Revisar el aviso de `stencil_store_op`.

Estado final: pantalla de entrada en vt7, brillo 100, 1,8 GB disponibles, batería 88 %.
