#!/bin/sh
# Instala el fusible GPU-por-defecto con vuelta automática a CPU y carga
# permanente de gpu_busy_percent.ko. NO SE EJECUTA SOLO: Amaro/Corvis lo
# corre a mano en la tablet, revisando antes qué hace. Pensado para correr
# como root en la SM-T220.
#
#   ./instalar.sh            instala (hace backup de todo lo que reemplaza)
#   ./instalar.sh --deshacer revierte al estado de antes de instalar
#
# Qué toca:
#   - /usr/bin/phoc y /usr/local/share/t220-ajustes/usr/bin/phoc: el wrapper
#     de este mismo directorio (fusible 35 s en vez de 25 s; sin cambios de
#     comportamiento más allá de eso).
#   - /var/lib/t220-gpu/modo: si no existe, lo crea en "gpu" (arranca en GPU
#     por defecto). Si ya existe, NO lo toca (no pisa una decisión manual).
#   - /lib/modules/$(uname -r)/extra/t220/gpu_busy_percent.ko: instala el
#     módulo ya compilado (kmod-gpu-busy/gpu_busy_percent.ko, generado con
#     "make" en ese directorio) + depmod -a.
#   - /etc/modules: agrega la línea "gpu_busy_percent" (el runlevel boot
#     "modules", ya activo, lo carga solo en cada arranque).
#   - /usr/local/libexec/t220-gpu-guard.sh + /etc/init.d/t220-gpu-guard +
#     runlevel default: vigilante externo (captura de pantalla + log) que
#     corre una vez por arranque.
#
# Reglas del turno C respetadas: no reinicia la tablet, no toca greetd,
# no hace apk upgrade. Todo reversible con --deshacer.

set -eu
D="$(cd "$(dirname "$0")" && pwd)"
BK=/root/instalar-gpu-fuse.backup
MOD_DIR="/lib/modules/$(uname -r)/extra/t220"

deshacer() {
	echo "Revirtiendo..."
	[ -f "$BK/phoc" ] && cp -p "$BK/phoc" /usr/bin/phoc && cp -p "$BK/phoc" /usr/local/share/t220-ajustes/usr/bin/phoc
	[ -f "$BK/modo" ] && cp -p "$BK/modo" /var/lib/t220-gpu/modo
	[ -f "$BK/etc-modules" ] && cp -p "$BK/etc-modules" /etc/modules
	rc-update del t220-gpu-guard default 2>/dev/null || true
	rm -f /etc/init.d/t220-gpu-guard /usr/local/libexec/t220-gpu-guard.sh
	rmmod gpu_busy_percent 2>/dev/null || true
	rm -f "$MOD_DIR/gpu_busy_percent.ko"
	depmod -a
	echo "Listo. Revisar /var/lib/t220-gpu/modo y /usr/bin/phoc a mano si algo no calza."
}

[ "${1:-}" = "--deshacer" ] && { deshacer; exit 0; }

[ -r "$D/kmod-gpu-busy/gpu_busy_percent.ko" ] || { echo "Falta compilar: cd $D/kmod-gpu-busy && make"; exit 1; }

mkdir -p "$BK"
[ -f "$BK/phoc" ] || cp -p /usr/bin/phoc "$BK/phoc"
[ -f "$BK/modo" ] || cp -p /var/lib/t220-gpu/modo "$BK/modo" 2>/dev/null || true
[ -f "$BK/etc-modules" ] || cp -p /etc/modules "$BK/etc-modules"

echo "1) Wrapper phoc (fusible 35 s)"
install -m 755 "$D/phoc" /usr/bin/phoc
install -m 755 "$D/phoc" /usr/local/share/t220-ajustes/usr/bin/phoc

echo "2) Fusible por defecto en gpu (solo si no existe todavía)"
mkdir -p /var/lib/t220-gpu
[ -f /var/lib/t220-gpu/modo ] || echo gpu > /var/lib/t220-gpu/modo

echo "3) Módulo gpu_busy_percent permanente"
mkdir -p "$MOD_DIR"
install -m 644 "$D/kmod-gpu-busy/gpu_busy_percent.ko" "$MOD_DIR/gpu_busy_percent.ko"
depmod -a
grep -qx gpu_busy_percent /etc/modules || echo gpu_busy_percent >> /etc/modules

echo "4) Vigilante externo (t220-gpu-guard)"
install -m 755 "$D/guard.sh" /usr/local/libexec/t220-gpu-guard.sh
install -m 755 "$D/t220-gpu-guard.initd" /etc/init.d/t220-gpu-guard
rc-update add t220-gpu-guard default

echo "Instalado. NADA de esto carga el módulo ni cambia de modo ahora mismo:"
echo "  - el módulo se carga en el PRÓXIMO arranque (servicio 'modules')."
echo "  - el modo gpu-por-defecto rige desde el PRÓXIMO arranque."
echo "Para probar sin reiniciar: 'modprobe gpu_busy_percent' y 'rc-service t220-gpu-guard start' a mano."
echo "Deshacer todo: $0 --deshacer"
