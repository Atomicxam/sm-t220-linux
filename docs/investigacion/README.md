# Investigación de rendimiento (hasta el 28-dic-2026)

Notas de trabajo en español, hechas con asistencia de IA sobre una sola SM-T220. Las rutas, fotos y datos crudos que citan no están en el repo.

- `01-gnome-limite-cpu.md` — GNOME Mobile: el hilo principal de gnome-shell gasta ~25 ms/cuadro; uclamp y mimalloc.
- `02-vallas-ab-jarana.md` — A/B de la rama `jarana/ge8320-fence-tests` (solo pantalla de bloqueo): sin diferencia medible.
- `03-fluidez-vulkan-y-gnome.md` — Vulkan/GL sintético, 3 vs 4 imágenes, GNOME.
- `04-rendimiento-driver.md`, `05-memoria-gpu.md` — cambios anteriores del driver, carreras y memoria.
- `herramientas/` — scripts de medición (CPU por cuadro). Son de un montaje concreto, no portables tal cual.
- `guard-experimental/` — parche NO instalado del vigilante de arranque. Pendiente: puede matar una sesión CPU de recuperación sana y no matar nada con dos `phoc` sin `phosh`.
