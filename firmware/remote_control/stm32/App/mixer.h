#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Ordinary RC_STOP and web lease expiry deliberately have no access to CH1.
 * A reset, a physical stop or a newer operator action invalidates stale writes. */
typedef struct { bool on; uint16_t rev; } mixer_state_t;
static inline void mixer_init(mixer_state_t *m, bool power_on, bool confirmed) {
    m->on=power_on && confirmed;
    m->rev=m->on?1u:2u;
}
static inline void mixer_update(mixer_state_t *m, bool on) {
    m->on=on;
    m->rev=m->rev>=32767u?1u:m->rev+1u;
}
static inline void mixer_set(mixer_state_t *m, int level, int expected, bool estop) {
    if(!estop && expected==m->rev && (level==0 || level==1))
        mixer_update(m,level==1);
}
