/* Mornye en la T220: ventana inicial que cabe en la pantalla (la app pide 1280x800, minimo 800x600). */
#define RTLD_NEXT ((void *)-1l)
extern void *dlsym(void *, const char *);
typedef struct { int x, y, w, h; } Rect;
typedef struct { int min_w, min_h, max_w, max_h, base_w, base_h, winc, hinc; double a, b; int g; } Geo;
extern void *gdk_display_get_default(void);
extern void *gdk_display_get_monitor(void *, int);
extern void gdk_monitor_get_geometry(void *, Rect *);
void gtk_window_set_default_size(void *win, int w, int h)
{
	static void (*real)(void *, int, int);
	void *d = gdk_display_get_default(), *m = d ? gdk_display_get_monitor(d, 0) : 0;
	Rect r = { 0, 0, 0, 0 };
	if (!real) real = dlsym(RTLD_NEXT, "gtk_window_set_default_size");
	if (m) gdk_monitor_get_geometry(m, &r);
	if (r.w > 0 && r.h > 0) {
		if (w > r.w * 9 / 10) w = r.w * 9 / 10;
		if (h > r.h * 8 / 10) h = r.h * 8 / 10;
		if (r.h > r.w) h = r.h * 7 / 10;
	}
	real(win, w, h);
}
void gtk_window_set_geometry_hints(void *win, void *wid, Geo *g, int mask)
{
	static void (*real)(void *, void *, Geo *, int);
	if (!real) real = dlsym(RTLD_NEXT, "gtk_window_set_geometry_hints");
	if (g && (mask & 2)) {	/* GDK_HINT_MIN_SIZE */
		if (g->min_w > 420) g->min_w = 420;
		if (g->min_h > 420) g->min_h = 420;
	}
	real(win, wid, g, mask);
}
