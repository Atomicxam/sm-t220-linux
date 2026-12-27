# Protocolo de medición SM-T220 / Nura y postmarketOS (pendiente de autorización de hardware)

Este documento y `benchmark_capture.py` son un plan experimental. No se ha ejecutado ningún benchmark de GPU real desde Jarana. No instala, cambia clocks, abre privilegios root, desactiva guardas ni flashea. El modo por defecto solo imprime comandos; `--run` exige confirmación deliberada de que el ICD ya está probado y un destino nuevo. No use el modo de ejecución hasta contar con la ventana de pruebas de Amaro/Corvis.

## Diseño A/B

1. Baseline A: mismo commit/ICD que está funcionando en la tablet, anotar hash (no asumir que el remoto es la instalación real), SO, versión Mesa/Zink, compositor, resolución/escala y frecuencia de pantalla. Si hay cambios de Corvis, establecer el nuevo baseline antes de comparar.
2. Candidato B: solo una diferencia. Para evaluar `7f520dd`, comparar HEAD con esa optimización deshabilitada/revertida localmente, conservando otros fixes posteriores, especialmente `8340c9d`. Para el parche local de vallas comparar el shim original y el candidato con mismo driver. No mezclar ambos experimentos.
3. Hacer prueba funcional y registrar HWR antes/después antes de medir. Cualquier incremento HWR, corrupción visible, cierre del compositor o salida anormal es un fallo de estabilidad, no una mejora de rendimiento. Nunca desactive el guardián de la sesión para completar una prueba.
4. Mantener misma resolución (800×600 para benchmark existente), entorno térmico, gobernador/reloj, compositor, batería/alimentación y escenario exacto. Registrar temperatura y frecuencia durante cada corrida, no solo al comienzo. Ordenar ejecuciones ABBA (alternar orden en otra sesión), dejar volver al mismo rango térmico y anotar si la caché es fría o caliente; no borrar cachés reales durante una sesión. Aumentar repeticiones para ruido; las corridas se hacen individualmente, no paralelas.
5. Medir Zink con glmark2-es2-wayland y Vulkan con vkmark. Los programas usan escenas distintas: comparar GL A vs GL B y Vulkan A vs Vulkan B, no cociente de sus Score. Para estimar sobrecoste Zink de verdad, se requiere una escena idéntica reproducida por ambas APIs, con composición/presentación equivalentes y mismos límites de sincronización.
6. Confirmar `GL_RENDERER` identifica Zink/PowerVR y `Device Name` identifica PowerVR; software o nombre no verificado invalida la puntuación. El nombre es evidencia, no una demostración independiente de ejecución física.
7. Recoger trazas individuales `T220_GPU_TRACE` del compositor con la herramienta previa `../trace/trace_report.py`. Los intervalos de retorno de commit no son FPS mostrados: para frame time de pantalla recoger tiempos de presentación del compositor/Wayland cuando estén disponibles; captura manual de latencia o vídeo de alta frecuencia solo con consentimiento y sin datos privados.
8. Adjuntar logs crudos, metadatos, muestreo térmico, conteo HWR y resultados. Comparar mediana y mínimo/máximo por API, y p50/p95/p99 de trazas del compositor separadamente. Registrar pérdida de rendimiento que solo se produce en guardas/fallback; no equiparar un timeout con un resultado válido.

## Uso del modo inofensivo

```sh
python3 benchmark_capture.py --api both --width 800 --height 600 --seconds 8 --repeats 3
```

Muestra los comandos y timeouts sin ejecutarlos. El modo activo se reserva para una sesión de hardware autorizada y un ICD ya validado. El script fuerza Zink solo en la prueba GL, selecciona explícitamente el ICD y quita overrides de software heredados. Registra SHA256 del manifiesto y, si la ruta de biblioteca se puede resolver, de la biblioteca. Un contador HWR solo es válido si se aporta una ruta conocida que devuelve un único entero acumulado; si no existe o hay reset se considera indeterminado, nunca cero. Cuando no se conoce el contador en tiempo real, obtener inicio/fin por proceso seguro ya validado en el equipo y aportarlos al análisis de trazas. El script no crea ni ajusta ese contador.

## Limitaciones pendientes

- El script no prueba el ICD experimental, no garantiza ausencia de errores GPU y no detecta un contador HWR no aportado. El modo activo requiere propietario informado y valores reales de la tablet.
- `power1_average` es estimación de tabla y utilización según el módulo de T220, no un medidor físico. Se omite de los criterios.
- Extraer un resultado de cada programa no verifica que el compositor haya presentado físicamente cada cuadro. Además, los timings de commit pueden verse afectados por idle, vsync y captura.
