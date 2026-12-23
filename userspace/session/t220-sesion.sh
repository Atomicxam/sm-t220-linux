# /etc/profile.d/t220-sesion.sh
# gnome-session pone QT_IM_MODULE=ibus si no hay nada; aca no hay ibus y el teclado
# en pantalla no se abre en apps Qt (Telegram). Con esto usan text-input de Wayland.
export QT_IM_MODULE=wayland
export QT_IM_MODULES="wayland"
# bwrap >= 0.12 exige openat2(), que el kernel 4.19 no tiene
export FLATPAK_BWRAP=/usr/local/libexec/bwrap-0.11
