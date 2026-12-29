#ifndef HOTARU_CORE_LOADER_H
#define HOTARU_CORE_LOADER_H

#include "core_bridge.h"

typedef struct {
    __typeof__(&session_core_start) start;
    __typeof__(&session_core_stop) stop;
    __typeof__(&session_core_pad) pad;
    __typeof__(&session_core_pin) pin;
    __typeof__(&session_core_sleep) sleep;
} session_core_api_t;

/* Main thread only. Keep the module resident across sessions. */
const session_core_api_t *session_core_load(const char *base_dir);
bool session_core_eligible(const config_host_t *host, const char *backend);

#endif
