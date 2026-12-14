#include "../stm32/App/mixer.h"
#include "../common/rc_control.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    mixer_state_t m;
    rc_control_t c;
    rc_control_init(&c,0);
    mixer_init(&m,true,true);
    assert(m.on);
    mixer_set(&m,0,1,false);
    assert(!m.on);
    mixer_set(&m,1,2,false);
    assert(m.on);
    rc_control_stop(&c,100);
    assert(m.on && !c.upper_output);
    mixer_set(&m,0,3,false);
    mixer_set(&m,1,2,false);
    assert(!m.on);
    mixer_set(&m,1,m.rev,true);
    assert(!m.on);
    mixer_init(&m,false,true);
    assert(!m.on);
    mixer_init(&m,true,false);
    assert(!m.on);
    puts("PASS independent mixer");
    return 0;
}
