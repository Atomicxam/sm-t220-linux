/* Freestanding: fuerza fallback de GLib a waitpid en kernels 4.19 con pidfd incompleto. Solo depende de musl __errno_location (resuelto en runtime). */
extern int *__errno_location(void);
#define ENOSYS 38
int pidfd_open(int pid, unsigned int flags){ (void)pid;(void)flags; *__errno_location()=ENOSYS; return -1; }
long syscall(long n, long a, long b, long c, long d, long e, long f){
  if(n==434){ *__errno_location()=ENOSYS; return -1; }   /* __NR_pidfd_open aarch64 */
  register long x8 __asm__("x8")=n;
  register long x0 __asm__("x0")=a; register long x1 __asm__("x1")=b;
  register long x2 __asm__("x2")=c; register long x3 __asm__("x3")=d;
  register long x4 __asm__("x4")=e; register long x5 __asm__("x5")=f;
  __asm__ volatile("svc #0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3),"r"(x4),"r"(x5):"memory","cc");
  if(x0<0 && x0>-4096){ *__errno_location()=(int)(-x0); return -1; }
  return x0;
}
