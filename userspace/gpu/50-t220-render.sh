# t220: en la sesión con GPU (phoc exporta WLR_RENDERER=gles2) las apps heredan GSK_RENDERER de /etc/t220-gsk
# (cairo por defecto: hoy GTK rinde mejor por CPU; "vulkan" para probar la GPU);
if [ "$WLR_RENDERER" != gles2 ]; then
	export GSK_RENDERER=cairo
	export LIBGL_ALWAYS_SOFTWARE=1
fi
export GLYCIN_DISABLE_SANDBOX=1
