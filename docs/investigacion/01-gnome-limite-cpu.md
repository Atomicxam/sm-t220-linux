# T220 · fluidez GNOME Mobile · Opus 28-dic-2026 (19:58–20:26)

**Conclusión:** en GNOME Mobile el límite **no está en el driver**. Es la CPU del hilo principal de gnome-shell, que gasta ~25 ms por cuadro. Con eso los cuadros salen a 33 ms (dos refrescos) en vez de 16,7 ms. Probé dos candidatos fuera del driver. uclamp no aporta. mimalloc da una mejora chica y repetible en CPU y en cuadros tardíos, pero no mueve los cuadros/s. No adopté nada.

## Condiciones
- Pantalla nativa tty8, GNOME `/mnt/gnome` (modo gpu), driver instalado m14 `b7b727d4` sin cambios.
- Lanzador propio: segundo greetd en vt8, todo en `/opt/t220-gpu/exp/opus28`. El `t220-gnome-session` instalado no se tocó.
- Batería 83% todo el tiempo (el cargador estaba conectado: "Charging"). Temperatura 42–43 °C. **HWR 0→0** en todas las corridas.
- Escena: abrir y cerrar la vista general con `dedo2.py`, igual que en Seda (mismos gestos). Cada gesto es una ventana de 1,9 s, con el contador `cuadros` del panel leído cada 2 ms.
- Métricas: CPU del hilo principal (`/proc/.../task/<pid>/stat`) por cuadro presentado, frecuencias cada 20 ms y núcleo donde corre el hilo.
- Archivos: `opus28/` (mide.py, resumen.py, uclamp.py, ses.sh, ab-*.sh, jsonl, fotos).

## Medido

### 1. Perfil del hilo principal (vista general, perf 12 s, 6 gestos)
| Componente | % |
|---|---|
| musl | 11,9 (asignador ~7–8; memcpy 0,7) |
| gallium/Zink | 11,2 |
| gobject | 10,2 |
| mozjs + JIT + gjs | ~19 |
| clutter | 9,7 |
| cogl | 9,6 |
| glib | 7,6 |
| kernel | 6,2 |
| **driver PowerVR** | **2,3** |

El driver no es el cuello. Lo que hay que reducir es el trabajo de CPU del shell.

### 2. Frecuencia
- El muestreo anterior (1 por segundo) sugería que la CPU no subía de 1351 MHz.
- A 20 ms: el clúster rápido pasa de 900–1484 a 2301 MHz en ~60 ms desde que empieza el gesto, y el hilo corre en CPU 0–3 el 93–99% del tiempo.
- Los peores cuadros (98–167 ms, y 714 ms en el primer gesto en frío) están al inicio del gesto.

### 3. A/B uclamp (util_min 768 en todos los hilos de gnome-shell; misma sesión, 3+3 bloques alternados, 36 gestos por variante)
| | cuadros/s activos | p50 | p95 | >50 ms | hilo principal |
|---|---|---|---|---|---|
| A base | 28,8 | 33,5 | 82,5 | 18,3% | 25,8 ms/cuadro |
| B uclamp | 26,9 | 33,8 | 67,3 | 21,5% | 25,2 ms/cuadro |

Sin mejora. La mediana de f0 subió poco (1484→1617). **Descartado.**

### 4. A/B mimalloc 2.5.2 *secure* (Alpine, solo extraído, LD_PRELOAD primero)
Seis sesiones GNOME nuevas, alternadas A B A B A B, cada una con calentamiento. Se verificó en `/proc/<pid>/maps` que B carga mimalloc y A no.

| bloque | cuadros/s | hilo principal ms/c | proceso ms/c | >50 ms | p95 |
|---|---|---|---|---|---|
| A1 | 27,8 | 25,4 | 31,1 | 22,2% | 84 |
| B1 | 29,4 | 23,5 | 28,8 | 15,1% | 52 |
| A2 | 29,0 | 25,1 | 31,0 | 16,9% | 80 |
| B2 | 26,8 | 23,7 | 29,2 | 15,0% | 67 |
| A3 | 26,1 | 24,7 | 30,5 | 21,3% | 68 |
| B3 | 28,1 | 24,1 | 30,1 | 18,5% | 67 |

- **Repetible en 3/3 pares:** menos CPU del hilo principal (−0,6 a −1,9 ms por cuadro, ~−5,6% en total) y menos cuadros de más de 50 ms (20,1% → 16,2% en total).
- **No repetible:** cuadros/s (B2 < A2) ni p50 (33,4–33,6 en ambos).
- Fotos CRTC de las 6 sesiones (`opus28/hoja-mi.png`): GNOME sin corrupción. Las tomé tras calentar, con la vista general cerrada (escritorio).

## Inferido (no probado)
- Los cuadros quedan anclados a 33 ms porque el hilo principal necesita ~25 ms de CPU por cuadro, más esperas. Para llegar a 16,7 ms habría que bajar a la mitad el trabajo de JS/clutter/cogl/gobject. Ningún ajuste de driver o asignador hace eso.
- mimalloc en variante no-secure (habría que compilarlo en PC de compilación) probablemente ahorraría algo más que la secure, pero el techo es el ~7–8% que hoy ocupa el asignador.
- Zink (11%) es costo de CPU de la traducción GL→Vulkan. Un GL nativo lo evitaría, pero no existe para GE8320.
- Lo que más puede mover los gestos está en gnome-shell: menos actores y efectos en la vista general (miniaturas de espacios de trabajo, sombras, desenfoque), por ejemplo con overlays JS como los que ya usamos. No lo probé.

## Phosh
No lo medí hoy. El dato previo (panel a 33 ms en p50 y 27 ms de promedio) tiene la misma firma de dos refrescos por cuadro. No verifiqué la causa.

## Estado en que quedó la tablet
- La sesión Phosh p3 en modo "uso" se cerró limpia por su mecanismo `cerrar` (HWR 0→0). Al terminar la relancé con el mismo comando (`lanza.sh /tmp/jabu.eDpBLe B uso uso`); tuve que borrar su `greetd.run` viejo.
- Está en tty8, en la pantalla de bloqueo; foto `opus28/final.png` correcta.
- **Diferencias con el estado inicial:** queda bloqueada (antes estaba abierta) y **Mornye no está abierto**. el dueño debe desbloquear y abrirlo si lo quiere.
- Driver `b7b727d4` sin cambios, nada instalado.
- Quedan los archivos de prueba en `/opt/t220-gpu/exp/opus28` (incluye el .apk y libmimalloc extraído, `v.data` de perf). Cero procesos residuales de mis sesiones.

## Propuesta
1. Si el dueño quiere el ~6% de CPU: probar mimalloc no-secure compilado en PC de compilación. Para adoptarlo, validar 30 min mixtos. Ganancia esperada: chica.
2. Para que se note en los gestos: perfilar la vista general por función JS/actor y recortar trabajo en gnome-shell (overlays reversibles).
3. Phosh: medir el panel con el mismo método (CPU de phosh/phoc por cuadro) antes de tocar el driver.
