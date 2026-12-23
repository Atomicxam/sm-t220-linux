#!/bin/sh
# Prepara /lib/firmware/mediatek/mt6765/scp.img para scp_fwload.
#
# El cargador del kernel espera la imagen MTK ENTERA, tal cual sale de la particion
# scp1 (loader + certificados + firmware + overlays). No hay que trocearla ni firmarla:
# la verificacion de firma del loader CM4 es un stub que siempre devuelve 0.
#
# Uso (en la tablet, como root):
#   ./scp-extraer-firmware.sh                 # busca la particion por nombre
#   ./scp-extraer-firmware.sh /ruta/scp1.img  # desde un volcado
#
# NO se guarda firmware propietario en este repositorio.

set -eu

DEST=/lib/firmware/mediatek/mt6765/scp.img

if [ $# -ge 1 ]; then
	SRC=$1
else
	SRC=$(readlink -f /dev/block/by-name/scp1 2>/dev/null || true)
	if [ -z "$SRC" ]; then
		for d in /dev/block/platform/*/by-name/scp1 /dev/disk/by-partlabel/scp1; do
			[ -e "$d" ] && SRC=$(readlink -f "$d") && break
		done
	fi
fi

if [ -z "${SRC:-}" ] || [ ! -e "$SRC" ]; then
	echo "no encuentro la particion scp1; pasala como argumento" >&2
	exit 1
fi

# Comprobar la magia MTK antes de copiar nada.
magic=$(dd if="$SRC" bs=4 count=1 2>/dev/null | od -An -tx4 | tr -d ' \n')
if [ "$magic" != "58881688" ]; then
	echo "magia inesperada en $SRC: 0x$magic (se esperaba 0x58881688)" >&2
	exit 1
fi

mkdir -p "$(dirname "$DEST")"
dd if="$SRC" of="$DEST" bs=1M count=1 status=none
chmod 644 "$DEST"

echo "listo: $DEST ($(stat -c %s "$DEST") bytes)"
echo "ahora:  echo 2 > /sys/kernel/scp_fwload/load   # ensayo en seco"
echo "        cat /sys/kernel/scp_fwload/status"
