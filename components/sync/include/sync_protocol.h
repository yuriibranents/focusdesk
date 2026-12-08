#ifndef SYNC_PROTOCOL_H
#define SYNC_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "focusdesk_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SYNC_MAX_PAYLOAD 8192
#define SYNC_MAX_EVENT_JSON 512
#define SYNC_MAX_ACK_JSON 64
#define SYNC_MAX_STATUS_JSON 256

/* Parse and validate an incoming schedule. */
fd_err_t sync_protocol_parse_schedule(
    const char *json,
    size_t len,
    schedule_t *out
);

/* Convert ISO 8601 UTC to Unix timestamp. */
bool sync_protocol_parse_utc(
    const char *text,
    fd_unix_t *out
);

/* Convert Unix timestamp to ISO 8601 UTC. */
bool sync_protocol_format_utc(
    fd_unix_t timestamp,
    char *out,
    size_t capacity
);

/* Build application-level schedule ACK. */
bool sync_protocol_build_ack(
    uint32_t version,
    char *out,
    size_t capacity
);

/* Build device status message. */
bool sync_protocol_build_status(
    bool online,
    const char *fw,
    uint32_t heap,
    uint32_t schedule_version,
    char *out,
    size_t capacity
);

/* Build an outgoing MQTT event. */
bool sync_protocol_build_event(
    const event_t *event,
    fd_unix_t utc,
    uint32_t paused_s,
    char *out,
    size_t capacity
);

#ifdef __cplusplus
}
#endif

#endif /* SYNC_PROTOCOL_H */