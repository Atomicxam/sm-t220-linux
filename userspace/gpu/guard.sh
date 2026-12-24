#!/bin/sh
# Vigila la primera entrada con GPU tras el arranque: si en 35 s no hay phosh
# dibujando de verdad (no solo vivo), fuerza modo=cpu y mata phoc.real; el
# siguiente ingreso entra por CPU. Pensado para correr una vez por arranque
# desde t220-gpu-guard.initd (runlevel default), no a mano.
L=/var/log/t220-sesion/sesion-user.log; B=$(grep -c '^===' "$L" 2>/dev/null || echo 0); i=0
while [ "$(grep -c '^===' "$L" 2>/dev/null || echo 0)" -le "$B" ]; do sleep 1; i=$((i+1)); [ $i -gt 7200 ] && exit; done
grep '^===' "$L" | tail -1 | grep -q 'modo=gpu' || { echo "entro en CPU" > /root/guard.res; exit; }
ok=0; for i in $(seq 1 35); do sleep 1; pgrep -u user -x phosh >/dev/null && ok=$((ok+1)) || ok=0; [ $ok -ge 14 ] && break; done
N=$(grep -n '^===' "$L" | tail -1 | cut -d: -f1); tail -n +$N "$L" > /root/gpu-intento.log; P=$(pgrep -u user -x phoc.real | head -1)
mal=$(grep -c 'failed test' /root/gpu-intento.log)
t220-en-sesion timeout 10 grim /tmp/gpu-sesion.png 2>/dev/null; s=$(stat -c %s /tmp/gpu-sesion.png 2>/dev/null)
if [ "$ok" -lt 14 ] || [ -z "$P" ] || [ "$mal" -gt 0 ]; then echo cpu > /var/lib/t220-gpu/modo; [ -n "$P" ] && kill "$P"; echo "MAL ok=$ok mal=$mal png=$s" > /root/guard.res
else echo "BIEN ok=$ok png=$s" > /root/guard.res; fi
