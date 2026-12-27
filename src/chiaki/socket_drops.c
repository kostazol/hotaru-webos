/* chiaki/socket_drops.c - Linux UDP receive drops for one stream, independent of port sharing */
#include "socket_drops.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

static uint64_t socket_inode(int fd) {
    struct stat st;
    return fd >= 0 && !fstat(fd, &st) && S_ISSOCK(st.st_mode) ? st.st_ino : 0;
}

session_socket_t session_socket_id(int fd) {
    struct sockaddr_storage addr;
    socklen_t len = sizeof(addr);
    uint64_t inode = socket_inode(fd);
    if (!inode || getsockname(fd, (struct sockaddr *)&addr, &len) ||
        (addr.ss_family != AF_INET && addr.ss_family != AF_INET6))
        return (session_socket_t){ 0 };
    return (session_socket_t){ .fd = fd, .inode = inode, .ipv6 = addr.ss_family == AF_INET6 };
}

static bool decimal(const char *field, uint64_t *value) {
    if (!field || field[0] < '0' || field[0] > '9') return false;
    char *end;
    errno = 0;
    *value = strtoull(field, &end, 10);
    return !errno && !*end;
}

int64_t session_socket_drops(session_socket_t stream, FILE *table) {
    if (!table || !stream.inode || socket_inode(stream.fd) != stream.inode) return -1;
    char line[512];
    while (fgets(line, sizeof(line), table)) {
        if (!strchr(line, '\n')) return -1;
        /* In both tables the queues and timers are colon-separated pairs, so
         * inode is field 10 and drops is field 13. Older kernels omit drops. */
        const char *spaces = " \t\r\n";
        char *save = NULL, *field = strtok_r(line, spaces, &save);
        for (int i = 1; field && i < 10; ++i) field = strtok_r(NULL, spaces, &save);
        uint64_t inode, drops;
        if (!decimal(field, &inode) || inode != stream.inode) continue;
        for (int i = 0; field && i < 3; ++i) field = strtok_r(NULL, spaces, &save);
        if (!decimal(field, &drops) || drops > UINT32_MAX || strtok_r(NULL, spaces, &save)) return -1;
        /* The session thread may have closed it while procfs was being read. */
        return socket_inode(stream.fd) == stream.inode ? (int64_t)drops : -1;
    }
    return -1;
}
