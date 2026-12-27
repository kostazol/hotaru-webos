/* chiaki/socket_drops.h - identify the stream socket at connect, before its fd can be reused */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    int fd;
    uint64_t inode;
    bool ipv6;
} session_socket_t;

/* Non-owning snapshot. A zero inode means the socket could not be identified. */
session_socket_t session_socket_id(int fd);

/* Read an open /proc/net/udp or udp6 table. The caller owns the file.
 * Returns -1 if the original socket or its drop counter is unavailable. */
int64_t session_socket_drops(session_socket_t stream, FILE *table);
