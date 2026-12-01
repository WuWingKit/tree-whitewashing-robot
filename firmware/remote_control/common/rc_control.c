#include "rc_control.h"
#include <string.h>
static int sign(int v) {return (v>0)-(v<0);}
void rc_control_init(rc_control_t *c,uint32_t now) {
    memset(c,0,sizeof(*c));c->last_tick=now;c->last_drive=now;
    c->zero_since[0]=now;c->zero_since[1]=now;
}
void rc_control_stop(rc_control_t *c,uint32_t now) {
    unsigned i;c->armed=0;c->upper_output=0;c->upper_seen=0;
    c->test_mode=RC_TEST_IDLE;c->test_seen=0;
    c->clamp_us=0;c->clamp_seen=0;
    for(i=0;i<2;i++) {
        if(c->output[i]) c->zero_since[i]=now;
        c->target[i]=0;c->output[i]=0;
    }
}
void rc_control_estop(rc_control_t *c,int pressed,uint32_t now) {
    c->estop=(uint8_t)(pressed!=0);
    if(pressed) rc_control_stop(c,now);
}
int rc_control_command(rc_control_t *c,const rc_frame_t *f,uint32_t now) {
    /* A newly arrived drive packet must not revive an already expired session. */
    if(c->armed && ((uint32_t)(now-c->last_drive)>=RC_TIMEOUT_MS ||
       (c->upper_seen && (uint32_t)(now-c->last_upper)>=RC_TIMEOUT_MS))) rc_control_stop(c,now);
    if(f->type==RC_STOP) {rc_control_stop(c,now);c->last_seq=f->seq;return 1;}
    if(f->type==RC_UPPER) {
        if(!c->armed || c->estop || f->left<0 || f->left>(int16_t)RC_UPPER_MASK || f->right) return 0;
        if(c->test_mode && f->left) return 0;
        /* A duplicated/old upper command cannot extend its own lease. */
        if(c->upper_seen && (int16_t)(f->seq-c->upper_seq)<=0) return 0;
        /* During an admitted work move the host sends zero upper heartbeats;
         * only the local work state owns the pump until completion or STOP. */
        c->upper_output=RC_IS_SPRAY(c->test_mode)?RC_UPPER_MASK:(uint8_t)f->left;
        c->upper_seen=1;c->upper_seq=f->seq;
        c->last_upper=now;c->last_seq=f->seq;return 1;
    }
    if(f->type==RC_CLAMP) {
        if(!c->armed || c->estop || c->test_mode || c->upper_output ||
           c->target[0] || c->target[1] || c->output[0] || c->output[1] || f->right!=1 ||
           f->left<RC_TEST_SERVO_MIN_US || f->left>RC_TEST_SERVO_MAX_US) return 0;
        if(c->clamp_seen && (int16_t)(f->seq-c->clamp_seq)<=0) return 0;
        c->clamp_us=(uint16_t)f->left;c->clamp_seq=f->seq;c->clamp_seen=1;c->last_seq=f->seq;return 1;
    }
    if(f->type==RC_WORK) {
        if(!c->armed || c->estop || c->test_mode || !c->clamp_us || c->upper_output ||
           c->target[0] || c->target[1] || c->output[0] || c->output[1] ||
           f->left<1 || f->left>RC_WORK_MAX_STEPS || f->right<0 || f->right>3) return 0;
        if(c->test_seen && (int16_t)(f->seq-c->test_seq)<=0) return 0;
        c->test_mode=(uint8_t)(RC_WORK_MOVE_A+f->right);
        c->test_value=(uint16_t)f->left;c->test_seq=f->seq;c->test_seen=1;c->test_started=now;
        c->upper_output=RC_IS_SPRAY(c->test_mode)?RC_UPPER_MASK:0;
        c->upper_seen=1;c->last_upper=now;c->last_seq=f->seq;return 1;
    }
    if(f->type==RC_ACTUATOR) {
        if(!c->armed || c->estop || c->test_mode || c->clamp_us || c->upper_output ||
           c->target[0] || c->target[1] || c->output[0] || c->output[1]) return 0;
        if(c->test_seen && (int16_t)(f->seq-c->test_seq)<=0) return 0;
        if(f->left==RC_TEST_SERVO) {
            if(f->right<RC_TEST_SERVO_MIN_US || f->right>RC_TEST_SERVO_MAX_US) return 0;
        } else if(f->left==RC_TEST_SLIDE_A || f->left==RC_TEST_SLIDE_B) {
            if(f->right<1 || f->right>RC_TEST_MAX_STEPS) return 0;
        } else if(f->left==RC_TEST_LIMITS) {
            if(f->right) return 0;
        } else return 0;
        c->test_mode=(uint8_t)f->left;c->test_value=(uint16_t)f->right;
        c->test_seen=1;c->test_seq=f->seq;c->test_started=now;
        return 1;
    }
    if(f->left>RC_MAX_DUTY || f->left < -RC_MAX_DUTY ||
       f->right>RC_MAX_DUTY || f->right < -RC_MAX_DUTY) return 0;
    if(f->type==RC_ARM && !f->left && !f->right && !c->estop) {
        rc_control_stop(c,now);c->armed=1;c->last_drive=now;c->last_seq=f->seq;return 1;
    }
    if(f->type!=RC_DRIVE || !c->armed || c->estop) return 0;
    if((c->test_mode || c->clamp_us) && (f->left || f->right)) return 0;
    c->target[0]=f->left;c->target[1]=f->right;
    c->last_drive=now;c->last_seq=f->seq;
    /* Zero commands stop immediately but keep the session armed. */
    if(!f->left && !f->right) {
        unsigned i;for(i=0;i<2;i++) {
            if(c->output[i]) c->zero_since[i]=now;
            c->output[i]=0;
        }
    }
    return 1;
}
void rc_control_tick(rc_control_t *c,uint32_t now) {
    unsigned i;
    if(!c->armed || c->estop || (uint32_t)(now-c->last_drive)>=RC_TIMEOUT_MS ||
       (c->upper_seen && (uint32_t)(now-c->last_upper)>=RC_TIMEOUT_MS)) {
        rc_control_stop(c,now);return;
    }
    if(RC_IS_WORK(c->test_mode) && (uint32_t)(now-c->test_started)>=RC_WORK_MAX_MS) {
        rc_control_stop(c,now);return;
    }
    if((c->test_mode==RC_TEST_SERVO && (uint32_t)(now-c->test_started)>=RC_TEST_SERVO_MS) ||
       (c->test_mode==RC_TEST_LIMITS && (uint32_t)(now-c->test_started)>=RC_TEST_LIMIT_CHECK_MS))
        c->test_mode=RC_TEST_IDLE;
    if((uint32_t)(now-c->last_tick)<10u) return;
    c->last_tick=now; /* No catch-up burst after a delayed main loop. */
    for(i=0;i<2;i++) {
        int goal=c->target[i],old=c->output[i],next;
        if(old && goal && sign(old)!=sign(goal)) goal=0;
        if(!old && goal && c->last_sign[i] && sign(goal)!=c->last_sign[i] &&
           (uint32_t)(now-c->zero_since[i])<RC_REVERSE_DEAD_MS) continue;
        next=old;
        if(next<goal) {next+=10;if(next>goal) next=goal;}
        if(next>goal) {next-=10;if(next<goal) next=goal;}
        if(!next && old) c->zero_since[i]=now;
        if(next) c->last_sign[i]=(int8_t)sign(next);
        c->output[i]=(int16_t)next;
    }
}
