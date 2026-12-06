/* Fire Loom sys/ioctl.h - I/O control */
#ifndef _SYS_IOCTL_H
#define _SYS_IOCTL_H

#include <sys/types.h>

#define _IO(x,y) ((unsigned long)((((x)<<8)|(y)))
#define _IOR(x,y,t) _IO(x,y)
#define _IOW(x,y,t) _IO(x,y)
#define _IOWR(x,y,t) _IO(x,y)

#define FIONREAD    _IOR('f', 127, long)
#define FIONBIO    _IOW('f', 126, long)
#define FIOASYNC   _IOW('f', 125, long)
#define FIOSETOWN  _IOW('f', 124, long)
#define FIOGETOWN  _IOR('f', 123, long)

#define SIOCGIFNAME    0x8910
#define SIOCGIFINDEX   0x8933
#define SIOCGIFFLAGS  0x8913
#define SIOCSIFFLAGS  0x8914
#define SIOCGIFADDR   0x8915
#define SIOCSIFADDR   0x8916
#define SIOCGIFMTU    0x8921
#define SIOCSIFMTU    0x8922

int ioctl(int fd, unsigned long request, ...);

#endif