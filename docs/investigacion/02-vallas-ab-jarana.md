# T220 · vallas instaladas (A) vs Jarana 8263205 (B) en Phosh real · 28-dic-2026

**Resultado: sin diferencia medible y sin fallos en ninguna. B no aporta fluidez; solo cambia caminos de error que aquí no se activaron.**

## Qué se comparó
- A: `/opt/t220-gpu/libt220gpu-vallas.so` ff17d9b2 (fuente 00bd0e2). B: `build/B.so` e6b55ade (fuente 8263205, clang/musl en PC de compilación, -Werror sin avisos, 19/19 simulaciones).
- A y B no salieron del mismo compilador. Mismo m14 b7b727d4, phoc-p3, GSK cairo y traza activada en ambas.
- Remoto al 28-dic: la rama jarana/ge8320-fence-tests sigue en 8263205 y main en 00bd0e2; nada nuevo.

## ¿Aplica a Phosh?
Sí, en modo GPU: `/usr/bin/phoc` carga la librería si `vallas=siempre`. Pero `/var/lib/t220-gpu/modo` está en `cpu` desde el 26-dic 16:49, así que **un ingreso normal a Phosh hoy no usa GPU ni ninguna de las dos librerías**. Esa sesión cayó antes de los 35 s de confirmación (phosh terminó; causa no probada). No se tocó.
Aparte: `guard.sh` busca `phoc.real`, pero el proceso se llama `phoc-p3`; puede marcar MAL una sesión sana (guard.res del 26-dic: ok=14, mal=0, "MAL"). Sin corregir.

## Revisión del código
- Ruta normal idéntica: crear valla, flush, duplicar, adjuntar IN_FENCE_FD, NONBLOCK.
- B mejora: si no puede adjuntar la valla, espera antes de presentar (A presentaba sin esperar); vuelve a buscar la propiedad si cambia el fd de DRM.
- B cambia el modeset: espera la valla hasta 2 s en vez de glFinish sin tope. Si vence, rechaza ese commit y degrada a glFinish. No se probó cómo reacciona phoc a ese rechazo.
- B exige un solo plano DRM; con más, degradaría. La T220 pasó (plano 29, propiedad 17).

## Medición
Pantalla nativa vt8, sesión `user`, orden A B B A B A A B, 10 repeticiones por gesto y sesión (40 por variante), toques en el himax real.

| Gesto (mediana) | A cuadros / 1er ms / prom ms | B |
|---|---|---|
| reloj → teclado | 23,5 / 68 / 33 | 23 / 68 / 33 |
| teclado → reloj | 22 / 71 / 33 | 22 / 69 / 33 |
| abrir panel | 20 / 43,5 / 33 | 20 / 44 / 33 |
| cerrar panel | 28 / 49 / 30 | 28 / 50 / 30 |

| Suma de 4 sesiones | A | B |
|---|---|---|
| vallas creadas / commits | 6950 / 6946 | 7061 / 7057 |
| fallback a glFinish, degradaciones, EBUSY, commits con error | 0 | 0 |
| flush p50/p95/p99 ms | 1,63 / 1,93 / 2,21 | 1,63 / 1,93 / 2,25 |
| entre commits p50/p95/p99 ms | 33,3 / 34,0 / 37,1 | 33,3 / 34,0 / 38,3 |
| espera en modeset inicial | 0,01-0,05 ms | 1,2-1,5 ms |
| HWR | 0 → 0 | 0 → 0 |

38-39 °C, ≥2526 MiB disponibles. Fotos CRTC: `fotos/hoja.png`, sin defectos visibles a ese tamaño. Se excluyen intervalos ≥300 ms (pausas entre gestos).

## Límites
- **Solo pantalla de bloqueo** (reloj, teclado de clave, panel). Pide el código de el dueño y no se eludió ni se intentó. Faltan cajón, apps, scroll, teclado, giro, apagar/encender pantalla y uso largo.
- Los caminos de error de B solo están probados en simulación. HWR 0 en unos 20 min no descarta los cuelgues históricos.

## Cómo probarlo a mano
1. Tablet en la pantalla de entrada, sin sesión abierta, y nada importante sin guardar.
2. En el equipo del agente: `~/.openclaw/workspace/main/proyectos/t220-gpu/jarana-ab/probar.sh B` (o `A` para comparar).
3. Desbloquear con el código y usar cajón, scroll, apps y panel.
4. Cerrar sesión en la tablet: vuelve a la entrada, borra lo temporal y deja datos en `datos/uso-*`. Desde el equipo del agente: `probar.sh cerrar` (se pierde lo no guardado).
Ensayado con B y `cerrar`; el cierre desde el menú de la tablet no está ensayado. Si la tablet se cuelga y hay que reiniciar, /tmp se vacía y el arranque es el de siempre. No tiene límite de tiempo.

## Recomendación
No reemplazar la instalada por fluidez. Guardar B como mejora de robustez, a decidir tras una prueba desbloqueada.

## Cierre
Entrada en tty7, responde al toque (`fotos/entrada-toque2.png`, `fotos/entrada-final.png`). Mismos md5 de driver, librería, phoc y phosh-session. `modo` sigue en cpu. Temporales borrados. Sin reinicio, flasheo ni cambios en repos. Detuve `user.user` (openrc-user), que había arrancado con mi primera sesión.
Archivos: `resumen.txt`, `resumen.py`, `lanza.sh`, `corre.sh`, `datos/`, `build/`.
