#!/bin/sh
# Carrera y regresión del envoltorio phoc + guard.sh. Todo sintético y con rutas redirigidas:
# phoc/pgrep/id/sleep/grim falsos, kill del guard solo anotado. Los PID de sesión son procesos reales.
# Uso: sh prueba-carrera.sh [phoc] [guard.sh]   (SH="busybox sh" para busybox)
cd "$(dirname "$0")" || exit 1
W=${1:-./phoc}; G=${2:-./guard.sh}; SH=${SH:-sh}
T=$(mktemp -d "$PWD/tmp.XXXXXX") || exit 1
REAL_SLEEP=$(command -v sleep)
trap 'for d in "$T"/c*; do : > "$d/parar"; done 2>/dev/null; "$REAL_SLEEP" 0.5; rm -rf "$T"' EXIT
fallos=0; N=0

# espera hasta ~10 s a que exista el archivo
esperar(){ n=0; while [ ! -e "$1" ]; do "$REAL_SLEEP" 0.05; n=$((n+1)); [ $n -gt 200 ] && { echo "FALLA timeout esperando ${1##*/}"; fallos=$((fallos+1)); return 1; }; done; }
ok(){ echo "ok    $1"; }
mal(){ echo "FALLA $1"; fallos=$((fallos+1)); }
modo_es(){ # nombre esperado(gpu|gpu-prueba|cpu)
	m=$(cat "$D/modo"); case "$m" in "cpu "*) m=cpu;; esac
	[ "$m" = "$2" ] && ok "$1" || mal "$1: modo=$(cat "$D/modo") (quería $2)"
}

nuevo(){ # modo inicial
	[ -n "$D" ] && { : > "$D/parar"; "$REAL_SLEEP" 0.2; }
	# directorio propio: un proceso rezagado de otro escenario no puede tocar este
	N=$((N+1)); D=$T/c$N; mkdir -p "$D/bin" "$D/proc" "$D/opt" "$D/log" "$D/phosh" "$D/phocs"
	echo "$1" > "$D/modo"; : > "$D/opt/libt220gpu.so"; : > "$D/matados"
	echo "=== viejo modo=gpu" > "$D/log/sesion-user.log"
	case "$SH" in busybox*) for a in sed cat timeout grep awk; do ln -s "$(command -v busybox)" "$D/bin/$a"; done;; esac
	cat > "$D/bin/id" <<E
#!/bin/sh
case "\$1" in -un) echo user;; -u) echo 1000;; esac
E
	# sleep 35 = plazo del envoltorio: espera la señal de la prueba. El resto: pausa corta.
	cat > "$D/bin/sleep" <<E
#!/bin/sh
[ "\$1" = 35 ] || exec "$REAL_SLEEP" 0.03
while [ ! -e "$D/plazo-\$S" ] && [ ! -e "$D/parar" ]; do "$REAL_SLEEP" 0.05; done
E
	cat > "$D/bin/pgrep" <<E
#!/bin/sh
case "\$4" in phosh) cat "$D"/phosh/* 2>/dev/null | grep . ;; *) [ -e "$D/identifica" ] && cat "$D"/phocs/* 2>/dev/null | grep . ;; esac
E
	# phoc falso: conserva el PID del envoltorio; crea su phosh según PHOSH=hijo|no
	cat > "$D/bin/phoc.real" <<E
#!/bin/sh
if [ "\${PHOSH:-hijo}" = hijo ]; then
	q=\$((900000+\$\$)); mkdir -p "$D/proc/\$q"; printf 'PPid:\t%s\n' \$\$ > "$D/proc/\$q/status"; echo \$q > "$D/phosh/\$S"
fi
[ -n "\${FALLA:-}" ] && echo "failed test"
echo \$\$ > "$D/phocs/\$S"
: > "$D/vivo-\$S"
while [ ! -e "$D/fin-\$S" ] && [ ! -e "$D/parar" ]; do "$REAL_SLEEP" 0.05; done
rm -f "$D/phosh/\$S" "$D/phocs/\$S"
E
	printf '#!/bin/sh\nexit 0\n' > "$D/bin/t220-en-sesion"
	chmod +x "$D/bin/id" "$D/bin/sleep" "$D/bin/pgrep" "$D/bin/phoc.real" "$D/bin/t220-en-sesion"
	sed -e '/LD_PRELOAD=/s/.*/:/' -e "s#/var/lib/t220-gpu/#$D/#g" -e "s#G=/opt/t220-gpu;#G=$D/opt;#" \
		-e "s#/opt/t220-gpu/#$D/opt/#g" -e "s#/var/log/t220-sesion/#$D/log/#g" -e "s#/usr/bin/phoc.real#$D/bin/phoc.real#" \
		-e "s#/sys/class/drm/#$D/drm/#g" -e "s#/etc/t220-gsk#$D/gsk#" -e "s#/proc/\$p/#$D/proc/\$p/#g" \
		-e "s#( confirmar )#( confirmar; : > $D/hecho-\$S )#" \
		-e "s#&& echo gpu > \"\$M\" ) >/dev/null#\&\& echo gpu > \"\$M\"; : > $D/hecho-\$S ) >/dev/null#" "$W" > "$D/phoc"
	sed -e "s#/var/log/t220-sesion/#$D/log/#g" -e "s#/var/lib/t220-gpu/#$D/#g" -e "s#/root/#$D/#g" \
		-e "s#/tmp/gpu-sesion.png#$D/png#g" -e "s#/proc/\$p/#$D/proc/\$p/#g" \
		-e "s#kill \"\$P\"#echo \"\$P\" >> $D/matados#" "$G" > "$D/guard.sh"
	if grep -qE '(^|[^a-z])kill "' "$D/guard.sh"; then echo "ABORTA: queda un kill real"; exit 1; fi
}
sesion(){ # nombre [VAR=valor...] : abre una sesión y espera a que su phoc esté vivo
	s=$1; shift
	env PATH="$D/bin:$PATH" S="$s" "$@" $SH "$D/phoc" >/dev/null 2>&1 &
	esperar "$D/vivo-$s"
}
plazo(){ : > "$D/plazo-$1"; esperar "$D/hecho-$1"; }         # cumple los 35 s
cerrar(){ : > "$D/fin-$1"; n=0; while [ -e "$D/phosh/$1" ]; do "$REAL_SLEEP" 0.05; n=$((n+1)); [ $n -gt 200 ] && break; done; }
guard_ini(){ rm -f "$D/guard.res"; PATH="$D/bin:$PATH" timeout 30 $SH "$D/guard.sh" >/dev/null 2>&1 & GP=$!; "$REAL_SLEEP" 0.4; }

echo "--- carrera: el guard decide cpu antes de los 35 s y phoc sigue vivo"
nuevo gpu; guard_ini; sesion A; r=$(esperar "$D/guard.res"; cut -d' ' -f1 "$D/guard.res")
[ "$r" = MAL ] && ok "guard MAL (no identifica phoc, no mata)" || mal "guard dijo '$r'"
plazo A; modo_es "el envoltorio no pisa el cpu del guard" cpu
nuevo gpu; guard_ini; sesion A FALLA=1; esperar "$D/guard.res"
plazo A; modo_es "failed test, phoc tarda en morir: queda cpu" cpu
nuevo gpu; sesion A; echo cpu > "$D/modo"; plazo A; modo_es "cpu escrito a mano se respeta" cpu
nuevo gpu; sesion A; echo gpu-prueba > "$D/modo"; plazo A; modo_es "gpu-prueba escrito a mano se respeta" gpu-prueba

echo "--- una sesión anterior no confirma otra"
nuevo gpu; sesion A; echo gpu > "$D/modo"; sesion B; plazo A; modo_es "A vence con B (gpu) pendiente" cpu
plazo B; modo_es "B se confirma sola después" gpu
nuevo gpu; sesion A; cerrar A; sesion B; plazo A; modo_es "A cerrada, B en CPU: A no confirma" cpu
nuevo gpu; sesion A PHOSH=no; sesion B; plazo A; modo_es "A viva sin phosh propio, phosh de B (CPU): no confirma" cpu
nuevo gpu; sesion A; u=$(cat "$D/modo"); echo gpu > "$D/modo"; sesion B; v=$(cat "$D/modo")
case "$SH:$u" in *:"cpu "?*) [ "$u" != "$v" ] && ok "marcas distintas por sesión" || mal "marca repetida";; *) mal "sin marca: '$u'";; esac

echo "--- regresión"
nuevo gpu; sesion A; modo_es "gpu: cpu mientras está a prueba" cpu; plazo A; modo_es "sin guard y sana: vuelve a gpu" gpu
cerrar A; sesion B; plazo B; modo_es "segunda sesión sin guard: vuelve a gpu" gpu
for f in 0 1; do
	nuevo gpu; : > "$D/identifica"; guard_ini
	if [ $f = 0 ]; then sesion A; q=BIEN w=gpu; else sesion A FALLA=1; q=MAL w=cpu; fi
	esperar "$D/guard.res"; r=$(cut -d' ' -f1 "$D/guard.res")
	[ "$r" = $q ] && ok "guard identifica phoc: $q" || mal "guard dijo '$r' (quería $q)"
	plazo A; modo_es "guard $q + envoltorio: queda $w" $w
done
nuevo gpu; sesion A PHOSH=no; plazo A; modo_es "sin phosh: queda cpu" cpu
nuevo gpu; sesion A; cerrar A; "$REAL_SLEEP" 0.3; plazo A; modo_es "phoc muerto antes de los 35 s: queda cpu" cpu
nuevo gpu-prueba; sesion A; : > "$D/plazo-A"; "$REAL_SLEEP" 0.5; modo_es "gpu-prueba no vuelve solo" cpu
[ ! -e "$D/hecho-A" ] && ok "gpu-prueba sin confirmador" || mal "gpu-prueba lanzó confirmador"
grep -q 'modo=gpu-prueba' "$D/log/sesion-user.log" && ok "gpu-prueba entra con GPU" || mal "gpu-prueba no entró con GPU"
nuevo cpu; sesion A; [ "$(cat "$D/modo")" = cpu ] && grep -q 'modo=cpu' "$D/log/sesion-user.log" && ok "cpu: no toca el fusible" || mal "cpu"
nuevo "cpu 00000000-vieja"; sesion A; grep -q 'modo=cpu' "$D/log/sesion-user.log" && ok "marca vieja tras reinicio se lee como cpu" || mal "marca vieja"

echo "--- candado: el guard escribe justo entre la comparación y la escritura"
nuevo gpu
if grep -q '&& echo gpu > "\$M"; } 9>>' "$D/phoc"; then
	sed -i "s#&& echo gpu > \"\$M\"; } 9>>#\&\& { : > $D/dentro; while [ ! -e $D/seguir ]; do \"$REAL_SLEEP\" 0.05; done; echo gpu > \"\$M\"; }; } 9>>#" "$D/phoc"
	sesion A; : > "$D/plazo-A"; esperar "$D/dentro"
	guard_ini; echo "=== x modo=gpu" >> "$D/log/sesion-user.log"; "$REAL_SLEEP" 2
	[ ! -e "$D/guard.res" ] && ok "guard espera el candado" || mal "guard no esperó"
	: > "$D/seguir"; wait $GP; esperar "$D/hecho-A"; modo_es "gana cpu del guard" cpu
else mal "este envoltorio no tiene candado"; fi

echo "--- sin flock utilizable"
nuevo gpu; printf '#!/bin/sh\nexit 127\n' > "$D/bin/flock"; chmod +x "$D/bin/flock"
sesion A; grep -q 'modo=gpu' "$D/log/sesion-user.log" && ok "igual entra con GPU" || mal "no entró"
plazo A; modo_es "fail-safe: no confirma, queda cpu" cpu

echo "fallos=$fallos"; [ $fallos -eq 0 ]
