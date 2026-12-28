
## 27 dic 04:18 Santiago — revisión en paralelo, sin ocupar T220
Otra tanda activa (t.sh PID 67567 en GL); sin duplicar prueba ni intervenir sesión, drivers o restauración. Fuente pareja/pareja.c SHA256 c68bec1f0c1234a35e7c7a267934a7b18b94d40dd6af30d3b01fe2c5b58d5e2b coincide con base3d/build.log; línea 322 condiciona blur. El error vec3/vec2 de base.md no reaparece. Binario 177d4ef4d869e6e84f85fdfcd505949883369c6c3e35489b35c9ec47c3854a83 coincide entre build.log y hashes; no releído en equipo ocupado.
- base3d/humo-{gl,vk}-malla.log y .png (foto.sh usa foto-crtc.py): ambos CRTC difieren de antes.png en región delimitada por (57,465)–(742,1325); no prueba equivalencia visual. 480×320, 15 s, GE8320, ambos rc=0, HWR 1149→1149, 38 °C final. GL Zink 891 cuadros, 59,3 fps, p95 retorno API 17,196 ms; VK 901, 60,0 fps, 17,251 ms. Ambos advierten FINISHME en pvr_arch_border.c:246.
- GNOME: vista 10,37–10,60 y lista 16,90–17,00 cuadros/s incluyen pausas; usar duración monotónica real registrada por tanda, no nominal ni último cuadro; separar actividad. No inferir bloqueos por p99.
- Humo, no A/B: GL/VK no aísla Zink ni mide por sí solo presentación. No atribuir HWR históricos ni modificar salto de baldosas sin reproducción. Exigir base válida, 3×60 s por variante alternadas y 30 min mixtos sin HWR nuevos, CRTC nativo. Sin A/B en esta revisión.

## 04:50 Mediciones y análisis de ruta 2: HECHOS. Candidatos: ninguno construido ni probado
Pantalla nativa tty8, driver m14 (b7b727d4) sin cambios, HWR 1149 antes y después de cada corrida. Fotos CRTC en base3d/ y fases/.

### 3D, ventana 780x1200, 3 corridas de 60 s por caso (serie3d.txt/.jsonl)
Cuadros por segundo en el panel (contador simpledrm); p95 / p99 en ms. 41-44 °C.
| escena | GL (Zink) | Vulkan directo |
|---|---|---|
| malla | 52,8-52,9 · 34 / 35 | 43,8-45,3 · 50 / 83 |
| textura | 59,3-59,4 · 18 / 20 | 47,6-48,1 · 35 / 50 |
| desenfoque | 32,6 · 35 / 36 | 32,4-32,5 · 51 / 83 |
A 480x320 todo da ~60 (techo del panel).

### Vulkan directo: por qué va más lento que GL
- Medido (fases/fases.txt): vkQueuePresentKHR bloquea lo que dura el render (textura 5,9 ms, malla 9,9, desenfoque 27). Calza con wait_before_present=true (pvr_wsi.c:88). El resto se espera en vkAcquireNextImageKHR: 14 ms de media en textura, hasta 61.
- Medido con WAYLAND_DEBUG (fases/lotes.txt): GNOME retiene cada buffer ~47-60 ms (unos 3 cuadros). Vulkan pide 3 imágenes y en la traza pierde cerca de 1 refresco de cada 4. GL rotó 4 buffers y no los agota.
- Más imágenes ayuda solo en parte (1 corrida de 15 s por caso, 3 -> 4 -> 5): textura 48,9 -> 50,4 -> 51,2; malla 43,5 -> 45,9 -> 47,2; desenfoque 32,0 -> 34,2 -> 34,8. Falta explicar el resto; sospecha sin probar: presentación en serie más el protocolo fifo-v1.

### GNOME: el límite no está en el driver
Reanálisis de la base sin pausas (activo.py): vista ~28 cuadros/s, lista ~22. Medición nueva (fases/quien.txt): 23 y 26.
- Vista general: hilo principal de gnome-shell 30,6 ms de CPU por cuadro, ocupado 72 % del tiempo activo. Repartido (JS 13 %, musl 11 %, clutter 10 %, gallium 10 %, gobject 9 %, glib 8 %); driver Vulkan 2 %. Sin un culpable único, igual que en FLUIDEZ-MIPMAPS.md.
- Lista GTK3: la propia app gasta 14,8 ms por cuadro y gnome-shell 12,4. ~25 % del CPU perfilado es memcpy en gnome-shell; muy probable que sea la copia del buffer wl_shm (pila sin símbolos). Esta escena mide GTK3 por CPU, no la GPU.

### Límites
- Contador de cuadros leído por sondeo cada 2 ms; perf y strace agregan carga. Los perfiles son de una pasada.
- No se reprodujo ninguna recuperación de GPU, así que las 29 históricas siguen sin causa. No se hizo la prueba mixta de 30 min: corresponde a un candidato.

### Propuesta, por orden (requiere decisión y revisión previa del driver)
1. Vulkan: subir el mínimo de imágenes a 4. Chico y reversible; ganancia medida de 1,5 a 2,4 cuadros/s. Cuesta ~4 MB por ventana completa.
2. Vulkan: presentar desde un hilo aparte sin quitar la espera. Toca sincronización; revisar antes el resultado ignorado de WaitForFences en wsi_common.c:2986.
3. GNOME: atacar JS y layout de la vista general. Optimizar más el driver no moverá los gestos.

### Cierre
Sesión de prueba cerrada, tty7 con greetd, foto base3d/final.png. Nada instalado. Quedan temporales en la tablet (/tmp/seda.EoKCip, /tmp/seda.hiDOJg) y en PC de compilación (/tmp/seda.BkhZby y la ruta de fases/destino-PC de compilación). El código instrumentado está en fases/pareja.c.

## 06:51 Validación mixta de 30 min: HECHA, sin fallos (tanda 3)
Valida la base instalada (m14, b7b727d4), no una mejora: no se construyó ningún candidato. Cambios congelados.

Corrida 06:19:00-06:50:18, pantalla nativa tty8, 31,3 min seguidos: 6 ciclos de vista general, lista, malla, textura y desenfoque (GL/Zink y Vulkan), 50 s por bloque, 36 bloques. Ventana 3D 780x1200. Datos en mixta/ (mixta.jsonl, mixta.txt, mixta.py).

- **Recuperaciones de GPU nuevas: 0** (HWR 1149 al inicio, en cada bloque y tras cerrar). Firmware OK.
- gnome-shell fue el mismo proceso toda la corrida. Los 24 bloques 3D terminaron con rc=0. (rc 143 en la lista es el cierre que hace el propio script.)
- Temperatura (zona 1): 38 -> 43 °C. Sin caída de rendimiento entre el primer y el último ciclo.
- Memoria: gnome-shell 170 -> 167 MB, disponible ~1,3-1,4 GB, swap 1143 -> 1148 MB. Sin crecimiento sostenido.

| escena | cuadros/s en panel (rango entre bloques) | p95 ms | p99 ms |
|---|---|---|---|
| vista general (tramos activos) | 27,7-28,5 | 64-67 | 100-101 |
| lista GTK3 (tramos activos) | 23,1-25,8 | 85-99 | 100-102 |
| malla GL / VK | 52,6-52,7 / 43,8-44,7 | 34 / 50 | 36 / 82-83 |
| textura GL / VK | 59,1 / 47,9-48,3 | 18 / 35 | 33-34 / 51 |
| desenfoque GL / VK | 32,4-32,5 / 32,3-32,6 | 35-36 / 51 | 36-49 / 61-83 |

Repite la serie de las 04:50 en todas las escenas 3D.

**Tirones: siguen ahí.** En la lista hubo 17-27 intervalos de más de 100 ms por bloque de 50 s, y 4-8 en la vista general. La base es estable, pero no fluida.

Fotos CRTC (mixta/hoja.png y sueltas): lista, malla y textura al inicio; lista, malla, textura y desenfoque al final; sin corrupción visible. Las dos fotos de los bloques de vista general cayeron en una pausa y muestran el escritorio; la vista abierta está en mixta/1-escritorio.png, de antes de la prueba.

### Límites
- Sin registro del kernel de la corrida: cuando lo revisé, el búfer de dmesg ya se había reescrito y solo cubría lo posterior al cierre. La ausencia de recuperaciones se apoya en el contador HWR.
- 30 min sin fallos no explican ni descartan las 29 recuperaciones históricas. No se probaron apps reales, video, suspensión ni teclado.
- En los bloques de GNOME se excluyen pausas de más de 300 ms (son las programadas entre gestos), así que un bloqueo real más largo no saldría en la tabla.

### Cierre
Sesión de prueba cerrada, tty7 con la pantalla de entrada (mixta/12-cierre.png), driver con el mismo MD5, nada instalado. Borrado mi temporal /tmp/seda.hCEldl. No toqué los de tandas anteriores: /tmp/seda.EoKCip y /tmp/seda.hiDOJg en la tablet, /tmp/seda.BkhZby y la ruta de fases/destino-PC de compilación en PC de compilación.
Pendiente de decisión de el dueño: la propuesta de las 04:50 (primero, 4 imágenes en Vulkan).

## 27 dic · Seda ab4 (ver ab4/informe.md y fotos CRTC)
18 pasadas 780×1200: FPS medianos 3→4 malla 49,8→56,6, tex 47,5→49,9, blur 32,4→34,4. Mixta 31:18 sin HWR nuevos, máx. 43 °C, disponible ≥1273 MiB en extremos; malla 47,2 (p95/p99 49,7/51,8 ms), no adoptar globalmente. Cierre tty7 verificado, temporal propio retirado.
