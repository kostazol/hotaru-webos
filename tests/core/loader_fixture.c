#include "chiaki/core_bridge.h"

unsigned session_core_abi(void) {
#ifdef wrong_abi
    return HOTARU_CORE_ABI + 1;
#else
    return HOTARU_CORE_ABI;
#endif
}

session_core_t *session_core_start(const config_host_t *host, const stream_settings_t *stream,
                                   const session_core_sink_t *sink) {
    (void)host;
    (void)stream;
    (void)sink;
    return NULL;
}

void session_core_stop(session_core_t *core) { (void)core; }
void session_core_pad(session_core_t *core, const session_pad_t *pad) {
    (void)core;
    (void)pad;
}
void session_core_pin(session_core_t *core, const char *pin) {
    (void)core;
    (void)pin;
}
#ifndef missing_symbol
bool session_core_sleep(session_core_t *core) {
    (void)core;
    return false;
}
#endif
