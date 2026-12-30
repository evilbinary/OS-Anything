/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 network backend placeholders for FFmpeg's enabled network stack.
 * The EL0 musl runtime does not expose a socket backend yet, so every socket
 * entry point fails cleanly with ENOSYS instead of leaving unresolved symbols
 * when an application links the complete static FFmpeg archive.
 */

#include <errno.h>
#include <netdb.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define STUB_RET() do { errno = ENOSYS; return -1; } while (0)

int socket(int domain, int type, int protocol) {
    (void)domain; (void)type; (void)protocol; STUB_RET();
}
int bind(int fd, const struct sockaddr *addr, socklen_t len) {
    (void)fd; (void)addr; (void)len; STUB_RET();
}
int connect(int fd, const struct sockaddr *addr, socklen_t len) {
    (void)fd; (void)addr; (void)len; STUB_RET();
}
int listen(int fd, int backlog) {
    (void)fd; (void)backlog; STUB_RET();
}
int accept(int fd, struct sockaddr *addr, socklen_t *len) {
    (void)fd; (void)addr; (void)len; STUB_RET();
}
int accept4(int fd, struct sockaddr *addr, socklen_t *len, int flags) {
    (void)fd; (void)addr; (void)len; (void)flags; STUB_RET();
}
int getsockname(int fd, struct sockaddr *addr, socklen_t *len) {
    (void)fd; (void)addr; (void)len; STUB_RET();
}
int getpeername(int fd, struct sockaddr *addr, socklen_t *len) {
    (void)fd; (void)addr; (void)len; STUB_RET();
}
int getsockopt(int fd, int level, int optname, void *optval, socklen_t *optlen) {
    (void)fd; (void)level; (void)optname; (void)optval; (void)optlen; STUB_RET();
}
int setsockopt(int fd, int level, int optname, const void *optval, socklen_t optlen) {
    (void)fd; (void)level; (void)optname; (void)optval; (void)optlen; STUB_RET();
}
int shutdown(int fd, int how) {
    (void)fd; (void)how; STUB_RET();
}
ssize_t recv(int fd, void *buf, size_t len, int flags) {
    (void)fd; (void)buf; (void)len; (void)flags; STUB_RET();
}
ssize_t recvfrom(int fd, void *buf, size_t len, int flags,
                 struct sockaddr *addr, socklen_t *addrlen) {
    (void)fd; (void)buf; (void)len; (void)flags; (void)addr; (void)addrlen;
    STUB_RET();
}
ssize_t send(int fd, const void *buf, size_t len, int flags) {
    (void)fd; (void)buf; (void)len; (void)flags; STUB_RET();
}
ssize_t sendto(int fd, const void *buf, size_t len, int flags,
               const struct sockaddr *addr, socklen_t addrlen) {
    (void)fd; (void)buf; (void)len; (void)flags; (void)addr; (void)addrlen;
    STUB_RET();
}
int gethostname(char *name, size_t len) {
    (void)name; (void)len; STUB_RET();
}
struct hostent *gethostbyname(const char *name) {
    (void)name; errno = ENOSYS; return NULL;
}
struct hostent *gethostbyaddr(const void *addr, socklen_t len, int type) {
    (void)addr; (void)len; (void)type; errno = ENOSYS; return NULL;
}
