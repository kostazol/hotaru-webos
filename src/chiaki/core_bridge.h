/* The optional LAN player. Build both sides from the same Hotaru revision.
 * No C++ objects or libchiaki handles cross this boundary. */
#ifndef HOTARU_CORE_BRIDGE_H
#define HOTARU_CORE_BRIDGE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "session.h"

typedef struct session_core session_core_t;

/* Called on Core threads. Copy any borrowed data needed after return. Refuse a
 * video unit if the queue is full so the sender can recover its references. */
typedef struct {
    void (*event)(const session_event_t *event);
    bool (*video)(const uint8_t *bytes, size_t size, int32_t lost, bool recovered);
    bool (*format)(uint8_t channels, uint8_t bits, uint32_t rate, uint32_t frames);
    bool (*audio)(const uint8_t *bytes, size_t size);
    void (*haptics)(const uint8_t *bytes, size_t size);
} session_core_sink_t;

#define HOTARU_CORE_API __attribute__((visibility("default")))

/* Bump when changing the callbacks or any struct shared with this module. */
#define HOTARU_CORE_ABI 1u
HOTARU_CORE_API unsigned session_core_abi(void);

/* Main thread only. Copy the arguments before returning. The sink may run
 * before start returns. After a failed start or stop no callbacks remain. */
HOTARU_CORE_API session_core_t *session_core_start(const config_host_t *host, const stream_settings_t *stream,
                                                   const session_core_sink_t *sink);
HOTARU_CORE_API void session_core_stop(session_core_t *core);
HOTARU_CORE_API void session_core_pad(session_core_t *core, const session_pad_t *pad);
HOTARU_CORE_API void session_core_pin(session_core_t *core, const char *pin);
HOTARU_CORE_API bool session_core_sleep(session_core_t *core);

#ifdef __cplusplus
}
#endif
#endif
