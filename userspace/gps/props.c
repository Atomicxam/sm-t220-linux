/* Sustituto del servicio de propiedades de Android para mnld. Anota cada consulta en /data/props.log */
typedef unsigned long size_t;
extern int open(const char *, int, ...); extern long write(int, const void *, size_t); extern int close(int);
extern size_t strlen(const char *); extern int strcmp(const char *, const char *);
static const char *T[][2] = {
  {"vendor.connsys.driver.ready", "yes"},
  {"persist.vendor.connsys.chipid", "0x6765"},
  {"vendor.connsys.adie.chipid", "0x6631"},
  {"vendor.service.nvram_init", "Ready"},
};
static void anota(const char *k, const char *v) {
  int f = open("/data/props.log", 01 | 0100 | 02000, 0644); if (f < 0) return;
  write(f, k, strlen(k)); write(f, "=", 1); write(f, v, strlen(v)); write(f, "\n", 1); close(f);
}
static int dame(const char *k, char *out, const char *def) {
  const char *v = def ? def : "";
  for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(k, T[i][0])) v = T[i][1];
  int n = 0; while (v[n] && n < 91) { out[n] = v[n]; n++; } out[n] = 0;
  anota(k, out); return n;
}
int property_get(const char *k, char *out, const char *def) { return dame(k, out, def); }
int __system_property_get(const char *k, char *out) { return dame(k, out, 0); }
int property_set(const char *k, const char *v) { anota(k, v); return 0; }
