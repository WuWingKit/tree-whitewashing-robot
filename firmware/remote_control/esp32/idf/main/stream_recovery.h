#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Invoked only for a confirmed, selected Hub child at the lowest profile.
 * No browser, HTTP or command activity counts as a complete JPEG. */
typedef struct {
    int64_t since_ms;
    unsigned attempts, good;
} stream_recovery_t;

static inline void stream_frame(stream_recovery_t *s, int64_t now) {
    if (now - s->since_ms >= 4500) s->good = 0;
    s->since_ms = now;
    if (s->good < 3) ++s->good;
    if (s->good >= 3) s->attempts = 0;
}

static inline bool stream_retry(stream_recovery_t *s, int64_t now, bool streaming) {
    if (!streaming) {
        s->since_ms = now;
        s->good = 0;
        return false;
    }
    if (s->attempts >= 2 || now - s->since_ms < (s->attempts ? 8000 : 4500)) return false;
    s->since_ms = now;
    s->good = 0;
    ++s->attempts;
    return true;
}
