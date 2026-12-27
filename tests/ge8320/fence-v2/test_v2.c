#define _GNU_SOURCE
#define dlsym mock_dlsym
#define ioctl mock_ioctl
#define poll mock_poll
#ifndef SHIM_SOURCE
#define SHIM_SOURCE "candidate.c"
#endif
#include SHIM_SOURCE
#undef dlsym
#undef ioctl
#undef poll
#include <assert.h>
#include <linux/sync_file.h>

static int add_result, wait_result, wait_error, waits, commits, adds, revents, seen_wait, interrupt_once;
static int status_calls, fence_status=1, status_ioctl_error, plane_count=1, fd_count=2;
static uint32_t planes[]={2,3}, props[]={10};
static uint64_t prop_values[]={0};
static t220_planeres resources={1,planes};
static t220_objprops properties={1,props,prop_values};
static t220_prop property={.prop_id=10,.name="IN_FENCE_FD"};
static t220_planeres *fake_gpr(int fd) {(void)fd; resources.count_planes=plane_count;return &resources;}
static t220_objprops *fake_gop(int fd,uint32_t obj,uint32_t type){(void)fd;(void)obj;(void)type;return &properties;}
static t220_prop *fake_gprop(int fd,uint32_t prop){(void)fd;(void)prop;return &property;}
static int fake_add(drmModeAtomicReqPtr req, uint32_t object, uint32_t prop, uint64_t value)
{ (void)req; (void)object; (void)prop; (void)value; adds++; return add_result; }
static int fake_commit(int fd, drmModeAtomicReqPtr req, uint32_t flags, void *data)
{ (void)fd; (void)req; (void)flags; (void)data; commits++; seen_wait=waits; return 0; }
void *mock_dlsym(void *handle, const char *symbol)
{ (void)handle; if (!strcmp(symbol,"drmModeAtomicCommit")) return (void*)fake_commit; if (!strcmp(symbol,"drmModeAtomicAddProperty")) return (void*)fake_add; if(!strcmp(symbol,"drmModeGetPlaneResources"))return (void*)fake_gpr; if(!strcmp(symbol,"drmModeObjectGetProperties"))return (void*)fake_gop; if(!strcmp(symbol,"drmModeGetProperty"))return (void*)fake_gprop; return NULL; }
int mock_ioctl(int fd, unsigned long request, ...)
{ (void)fd; (void)request; va_list ap; va_start(ap,request); if(request==SYNC_IOC_FILE_INFO){ struct sync_file_info *x=va_arg(ap,struct sync_file_info*); va_end(ap); status_calls++; if(status_ioctl_error){errno=ENOTTY; return -1;} if(x->num_fences){struct sync_fence_info *f=(void*)(uintptr_t)x->sync_fence_info;for(int i=0;i<fd_count;i++)f[i].status=i==fd_count-1?fence_status:1;} x->num_fences=fd_count; x->status=1; return 0;} struct t220_ver *v=va_arg(ap,struct t220_ver*); va_end(ap); snprintf(v->n,v->nl+1,"t220-simpledrm"); return 0; }
int mock_poll(struct pollfd *fds, nfds_t nfds, int timeout)
{ assert(nfds==1 && timeout>0 && timeout<=2000); waits++; if (interrupt_once && waits==1) { errno=EINTR; return -1; } fds[0].revents=revents; errno=wait_error; return wait_result; }
int main(int argc, char **argv)
{
 assert(argc==2); const char *mode=argv[1];
 setenv("T220_GPU_MODE","fence",1); program_invocation_short_name="phoc-fence-test";
 int f=open("/dev/null",O_RDONLY); assert(f>=0);
 in_fence_prop_id=10; in_fence_plane_id=2;
#ifdef NEW_V2
 in_fence_drm_fd=123;
#endif
  pending_fence_fd=f; flushes_since_commit=1;
 add_result=0; wait_result=1; revents=POLLIN;
 int expect_wait=0, expect_commit=1, expect_rc=0, expect_add=1, expect_status=0; uint32_t flags=0;
 if (!strcmp(mode,"fast")) { }
 else if (!strcmp(mode,"missing")) { in_fence_prop_id=-1; expect_add=0; expect_wait=1; }
 else if (!strcmp(mode,"addfail")) { add_result=-ENOMEM; expect_wait=1; }
 else if (!strcmp(mode,"timeout")) { in_fence_prop_id=-1; expect_add=0; wait_result=0; revents=0; expect_wait=1; expect_commit=0; expect_rc=-ETIMEDOUT; }
 else if (!strcmp(mode,"pollerr")) { add_result=-EINVAL; revents=POLLERR; expect_wait=1; expect_commit=0; expect_rc=-EIO; }
 else if (!strcmp(mode,"invalid")) { add_result=-EINVAL; revents=POLLNVAL; expect_wait=1; expect_commit=0; expect_rc=-EIO; }
 else if (!strcmp(mode,"interrupted")) { add_result=-EINVAL; interrupt_once=1; expect_wait=2; }
 else if (!strcmp(mode,"hup")) { add_result=-EINVAL; revents=POLLHUP; expect_wait=1; expect_commit=0; expect_rc=-EIO; }
 else if (!strcmp(mode,"syscallerr")) { add_result=-EINVAL; wait_result=-1; wait_error=EBADF; expect_wait=1; expect_commit=0; expect_rc=-EBADF; }
 else if (!strcmp(mode,"statuserror")) { add_result=-EINVAL; fence_status=-EIO; expect_wait=1; expect_commit=0; expect_rc=-EIO; expect_status=2; }
 else if (!strcmp(mode,"statusioctl")) { add_result=-EINVAL; status_ioctl_error=1; expect_wait=1; expect_commit=0; expect_rc=-ENOTTY; expect_status=1; }
 else if (!strcmp(mode,"statuszero")) { add_result=-EINVAL; fd_count=0; expect_wait=1; expect_commit=0; expect_rc=-EIO; expect_status=1; }
 else if (!strcmp(mode,"statuslarge")) { add_result=-EINVAL; fd_count=257; expect_wait=1; expect_commit=0; expect_rc=-EIO; expect_status=1; }
 else if (!strcmp(mode,"testonly")) { flags=T220_DRM_MODE_ATOMIC_TEST_ONLY; expect_add=0; expect_wait=1; expect_status=2; }
 else if (!strcmp(mode,"modesettimeout")) { flags=T220_DRM_MODE_ATOMIC_ALLOW_MODESET; wait_result=0; revents=0; expect_add=0; expect_wait=1; expect_commit=0; expect_rc=-ETIMEDOUT; }
 else if (!strcmp(mode,"multiplane")) { in_fence_prop_id=-2; plane_count=2; expect_add=0; expect_wait=1; expect_status=2; }
 else if (!strcmp(mode,"singleplane")) { in_fence_prop_id=-2; }
 else if (!strcmp(mode,"replacement")) { int f2=open("/dev/null",O_RDONLY);assert(f2>=0);set_pending_fence(f2); int old_closed=fcntl(f,F_GETFD)==-1 && errno==EBADF;cleanup_atexit(); int new_closed=fcntl(f2,F_GETFD)==-1 && errno==EBADF; printf("replacement: old_closed=%d new_closed=%d\n",old_closed,new_closed); return !(old_closed && new_closed && pending_fence_fd==-1); }
 else if (!strcmp(mode,"empty")) { close(f); f=-1; pending_fence_fd=-1; expect_add=0; }
 else return 2;
 if (!strcmp(mode,"missing") || !strcmp(mode,"addfail") || !strcmp(mode,"interrupted")) expect_status=2;
 int rc=drmModeAtomicCommit(123,NULL,flags,NULL);
 int closed=(f<0 || (fcntl(f,F_GETFD)==-1 && errno==EBADF));
 printf("%s: rc=%d adds=%d waits=%d commits=%d wait_before_commit=%d closed=%d status_calls=%d\n", mode,rc,adds,waits,commits,seen_wait,closed,status_calls);
 return !(rc==expect_rc && adds==expect_add && waits==expect_wait && commits==expect_commit && (!expect_commit || seen_wait==expect_wait) && closed && status_calls==expect_status);
}
