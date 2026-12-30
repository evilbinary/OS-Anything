/* Minimal e2fsprogs libuuid configuration for OS-Anything EL0 / musl. */
#ifndef UUID_CONFIG_H
#define UUID_CONFIG_H

#define HAVE_INTTYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_STDLIB_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_WAIT_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SRANDOM 1

#endif
