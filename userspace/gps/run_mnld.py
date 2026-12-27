#!/usr/bin/python3 -I
# Lanza mnld de Android dentro de /root/gps-android, como lo haria init (socket "mnld")
import os, socket, subprocess, sys
D = '/root/gps-android'
for s, d in (('/dev', D + '/dev'), ('/proc', D + '/proc'), ('/sys', D + '/sys')):
    if not os.path.ismount(d):
        subprocess.run(['mount', '--bind', s, d], check=True)
os.makedirs('/dev/socket', exist_ok=True)
p = '/dev/socket/mnld'
if os.path.exists(p): os.unlink(p)
k = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); k.bind(p); k.listen(4)
os.set_inheritable(k.fileno(), True)
env = {'ANDROID_SOCKET_mnld': str(k.fileno()), 'ANDROID_ROOT': '/system', 'ANDROID_DATA': '/data', 'PATH': '/system/bin:/vendor/bin', 'LD_PRELOAD': '/vendor/lib64/libprops.so'}
os.chroot(D); os.chdir('/')
os.execve('/vendor/bin/mnld', ['/vendor/bin/mnld'], env)
