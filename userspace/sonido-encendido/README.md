# Sonido de encendido

Suena una vez por arranque, directo a ALSA (`plughw:0,0`), cuando aparece la pantalla de entrada
(`phrog`) y antes de que exista PulseAudio. Silencio entre las 00:00 y las 07:00. Volumen aplicado
dentro del propio WAV (no hay control de volumen aquí).

- `t220-encendido`: script principal, instalado en `/usr/local/bin/t220-encendido`.
- `t220-ztono.start`: lo lanza en segundo plano; instalado en `/etc/local.d/` (runlevel `local`).
- El WAV (`/usr/local/share/t220/encendido.wav`) se genera aparte (ver `proyectos/t220-sonido-encendido/`
  en el workspace del agente: `chime.py`, dos voces que se cruzan en un acorde de Re mayor con novena).
