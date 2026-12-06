#include "rc_spray_bench.h"

#define SERVO_MIN 600
#define SERVO_MAX 2400
#define SERVO_SETTLE_MS 650u
#define SERVO_HOLD_MS 180u
#define SERVO_DEADLINE_MS 1800u
#define SPRAY_MIN_SPAN 16
#define SLIDE_GRACE_MS 250u

static bool valid_profile(const spray_profile_t *p) {
    return p->travel>=SPRAY_MIN_SPAN && p->travel<=RC_SPRAY_MAX_POSITION &&
           p->opened>=SERVO_MIN && p->opened<=SERVO_MAX &&
           p->closed>=SERVO_MIN && p->closed<=SERVO_MAX && p->opened!=p->closed;
}

bool spray_saved(const spray_bench_t *bench) {return valid_profile(&bench->stored);}

static bool profile_matches(const spray_bench_t *bench) {
    return spray_saved(bench) && bench->high==bench->stored.travel &&
           bench->opened==bench->stored.opened && bench->closed==bench->stored.closed &&
           bench->up_a==bench->stored.up_a;
}

bool spray_ready(const spray_bench_t *bench) {
    return bench->low_set && bench->position>=0 && bench->position<=bench->high &&
           profile_matches(bench);
}

static bool save_profile(spray_bench_t *bench, const spray_outputs_t *io) {
    const spray_profile_t profile={bench->high,bench->opened,bench->closed,bench->up_a};
    if(!bench->low_set || !valid_profile(&profile)) return true;
    if(!profile_matches(bench)) {
        if(!io->save || !io->save(&profile)) {
            bench->reason=SPRAY_STOP_SAVE;
            return false;
        }
        bench->stored=profile;
    }
    bench->reason=0;
    return true;
}

bool spray_calibrating(const spray_bench_t *bench) {
    return bench->state==SPRAY_CALIBRATE || bench->state==SPRAY_DONE;
}

static bool running(const spray_bench_t *bench) {
    return bench->state>=SPRAY_OPEN_FIRST && bench->state<=SPRAY_RETURN;
}

void spray_stop(spray_bench_t *bench, const spray_outputs_t *io, spray_stop_reason_t reason) {
    if(bench->state==SPRAY_OFF || bench->state==SPRAY_FAULT) return;
    io->shutdown();
    bench->pump=false;
    bench->slide_delta=0;
    bench->servo_pending=false;
    bench->hold_mode=0;
    bench->low_set=false;
    bench->state=SPRAY_FAULT;
    bench->reason=(uint8_t)reason;
}

void spray_guard(spray_bench_t *bench, const spray_outputs_t *io, bool estop, uint32_t now) {
    if(estop) spray_stop(bench,io,SPRAY_STOP_ESTOP);
    else if(running(bench) && (int32_t)(now-bench->cycle_end)>=0)
        spray_stop(bench,io,SPRAY_STOP_CYCLE_DEADLINE);
    if(now-bench->lease_at>=RC_SPRAY_MCU_TIMEOUT_MS) bench->hold_mode=0;
}

static bool move(spray_bench_t *bench, const spray_outputs_t *io,
                 int16_t delta, uint16_t hz, uint32_t now) {
    const uint32_t count=(uint32_t)(delta>0?delta:-delta);
    if(!io->slide_start(delta>0?bench->up_a:!bench->up_a,(uint16_t)count,hz)) {
        spray_stop(bench,io,SPRAY_STOP_SLIDE);
        return false;
    }
    bench->slide_delta=delta;
    bench->slide_at=now+(count*1000u+hz-1u)/hz+SLIDE_GRACE_MS;
    return true;
}

static bool send_servo(spray_bench_t *bench, const spray_outputs_t *io,
                       uint16_t target, uint32_t now) {
    if(!io->servo_send(target,now)) return false;
    bench->servo=target;
    bench->servo_at=now;
    bench->servo_pending=true;
    return true;
}

static bool valid_trim(int16_t arg) {return arg==5 || arg==-5 || arg==20 || arg==-20;}

static bool trim_servo(spray_bench_t *bench, const spray_outputs_t *io, int16_t arg, uint32_t now) {
    const int servo=(int)bench->servo+arg;
    return valid_trim(arg) && servo>=SERVO_MIN && servo<=SERVO_MAX &&
           send_servo(bench,io,(uint16_t)servo,now);
}

static int16_t bounded_jog(const spray_bench_t *bench,int16_t delta) {
    const int32_t low=bench->low_set?0:-RC_SPRAY_MAX_POSITION;
    const int32_t high=bench->low_set && bench->high?bench->high:RC_SPRAY_MAX_POSITION;
    const int32_t target=bench->position+delta;
    if(target<low) return (int16_t)(low-bench->position);
    if(target>high) return (int16_t)(high-bench->position);
    return delta;
}

static bool calibrate(spray_bench_t *bench, const spray_outputs_t *io,
                      int16_t op, int16_t arg, uint32_t now) {
    if(bench->slide_delta || bench->servo_pending || bench->hold_mode) return false;
    switch(op) {
    case RC_SPRAY_RESET_CAL:
        if(arg) return false;
        bench->low_set=false;
        bench->position=bench->high=0;
        bench->opened=bench->closed=0;
        bench->servo_known=false;
        bench->reason=0;
        return true;
    case RC_SPRAY_DIRECTION:
        if(bench->low_set || bench->high || (arg!=0 && arg!=1)) return false;
        bench->up_a=arg!=0;
        return true;
    case RC_SPRAY_JOG_RATE:
        if(arg<RC_SPRAY_MIN_HZ || arg>RC_SPRAY_MAX_HZ) return false;
        bench->jog_hz=(uint16_t)arg;
        return true;
    case RC_SPRAY_JOG:
        if(!arg || arg< -RC_SPRAY_JOG_MAX || arg>RC_SPRAY_JOG_MAX ||
           (bench->jog_hz<400 && (arg<-128 || arg>128)) ||
           bounded_jog(bench,arg)!=arg) return false;
        return move(bench,io,arg,bench->jog_hz,now);
    case RC_SPRAY_HOLD_SLIDE:
    case RC_SPRAY_HOLD_SERVO:
        if((op==RC_SPRAY_HOLD_SLIDE && (!arg || arg<-RC_SPRAY_JOG_MAX || arg>RC_SPRAY_JOG_MAX)) ||
           (op==RC_SPRAY_HOLD_SERVO && !valid_trim(arg))) return false;
        bench->hold_mode=(uint8_t)op;
        bench->hold_arg=arg;
        return true;
    case RC_SPRAY_MARK_LOW:
        if(arg || bench->low_set) return false;
        bench->position=0;
        bench->low_set=true;
        return save_profile(bench,io);
    case RC_SPRAY_MARK_HIGH:
        if(arg || !bench->low_set || bench->high || bench->position<SPRAY_MIN_SPAN) return false;
        bench->high=bench->position;
        return save_profile(bench,io);
    case RC_SPRAY_SERVO_TRIM:
        return trim_servo(bench,io,arg,now);
    case RC_SPRAY_MARK_OPEN:
    case RC_SPRAY_MARK_CLOSE:
        if(arg || !bench->servo_known) return false;
        if(op==RC_SPRAY_MARK_OPEN) {
            if(bench->servo==bench->closed) return false;
            bench->opened=bench->servo;
        } else {
            if(bench->servo==bench->opened) return false;
            bench->closed=bench->servo;
        }
        return save_profile(bench,io);
    case RC_SPRAY_SAVE:
        return !arg && bench->low_set && bench->high && bench->opened && bench->closed &&
               save_profile(bench,io);
    default: return false;
    }
}

void spray_command(spray_bench_t *bench, const spray_outputs_t *io,
                   const rc_frame_t *command, uint16_t servo, uint32_t now) {
    const int16_t op=command->left, arg=command->right;
    if(op==RC_SPRAY_EXIT && !arg && bench->state==SPRAY_FAULT) {
        bench->state=SPRAY_OFF;
        bench->last_command=command->seq;
        bench->result=RC_SPRAY_OK;
        return;
    }
    if(op==RC_SPRAY_ENTER && !arg) {
        if(!spray_calibrating(bench)) {
            if((bench->state!=SPRAY_OFF && bench->state!=SPRAY_FAULT) || io->servo_busy()) return;
            const spray_profile_t stored=bench->stored;
            *bench=(spray_bench_t){.state=SPRAY_CALIBRATE};
            bench->stored=stored;
            bench->jog_hz=RC_SPRAY_DEFAULT_JOG_HZ;
            bench->servo=servo;
            bench->up_a=true;
            if(spray_saved(bench)) {
                bench->up_a=stored.up_a;
                bench->high=stored.travel;
                bench->opened=stored.opened;
                bench->closed=stored.closed;
            }
        }
        bench->hold_mode=0;
        bench->lease_at=now;
        bench->last_command=bench->heartbeat_seq=command->seq;
        bench->result=RC_SPRAY_OK;
        return;
    }
    if(!spray_calibrating(bench)) return;
    if(op==RC_SPRAY_HEARTBEAT && (arg==0 || arg==1) &&
       (int16_t)(command->seq-bench->heartbeat_seq)>0) {
        if(!arg) bench->hold_mode=0;
        bench->heartbeat_seq=command->seq;
        bench->lease_at=now;
        return;
    }
    if(op==RC_SPRAY_HEARTBEAT || (int16_t)(command->seq-bench->last_command)<=0) return;
    bench->last_command=command->seq;
    bench->result=RC_SPRAY_REJECTED;
    if(op==RC_SPRAY_EXIT && !arg) {
        spray_stop(bench,io,SPRAY_STOP_OPERATOR);
        bench->state=SPRAY_OFF;
        bench->result=RC_SPRAY_OK;
    } else if(now-bench->lease_at>=RC_SPRAY_MCU_TIMEOUT_MS) {
        return;
    } else if((op==RC_SPRAY_AUTO_DRY || op==RC_SPRAY_AUTO_WET) &&
              !bench->slide_delta && !bench->servo_pending && !bench->hold_mode && spray_ready(bench) &&
              arg>=RC_SPRAY_MIN_HZ && arg<=RC_SPRAY_MAX_HZ) {
        bench->state=SPRAY_OPEN_FIRST;
        bench->wet=op==RC_SPRAY_AUTO_WET;
        bench->hz=(uint16_t)arg;
        const uint32_t total=(uint32_t)(bench->position+2*bench->high);
        bench->cycle_end=now+(total*1000u/bench->hz)*2u+25000u;
        bench->result=RC_SPRAY_OK;
    } else if(calibrate(bench,io,op,arg,now)) {
        bench->state=SPRAY_CALIBRATE;
        bench->result=RC_SPRAY_OK;
    }
}

static void jog_held(spray_bench_t *bench,const spray_outputs_t *io,uint32_t now) {
    if(bench->hold_mode==RC_SPRAY_HOLD_SERVO) {
        if(!trim_servo(bench,io,bench->hold_arg,now)) bench->hold_mode=0;
    } else if(bench->hold_mode==RC_SPRAY_HOLD_SLIDE) {
        const int16_t cap=(int16_t)(bench->jog_hz/20u);
        int16_t delta=bench->hold_arg;
        if(delta>cap) delta=cap;
        if(delta<-cap) delta=-cap;
        delta=bounded_jog(bench,delta);
        if(delta) (void)move(bench,io,delta,bench->jog_hz,now);
        else bench->hold_mode=0;
    }
}

void spray_tick(spray_bench_t *bench, const spray_outputs_t *io, bool estop, uint32_t now) {
    bool settled=false;
    spray_guard(bench,io,estop,now);
    if(bench->state==SPRAY_OFF || bench->state==SPRAY_FAULT) return;
    if(bench->slide_delta) {
        const spray_slide_t slide=io->slide_status();
        if(slide==SPRAY_SLIDE_FAILED || (slide==SPRAY_SLIDE_RUNNING && (int32_t)(now-bench->slide_at)>=0)) {
            spray_stop(bench,io,SPRAY_STOP_SLIDE);
            return;
        }
        if(slide==SPRAY_SLIDE_RUNNING) return;
        bench->position+=bench->slide_delta;
        bench->slide_delta=0;
    }
    if(bench->servo_pending) {
        if(now-bench->servo_at>=SERVO_DEADLINE_MS) {
            spray_stop(bench,io,SPRAY_STOP_SERVO);
            return;
        }
        if(io->servo_busy()) return;
        const uint32_t settle_ms=bench->hold_mode==RC_SPRAY_HOLD_SERVO?SERVO_HOLD_MS:SERVO_SETTLE_MS;
        if(now-bench->servo_at<settle_ms) return;
        bench->servo_pending=false;
        bench->servo_known=true;
        settled=true;
    }
    switch(bench->state) {
    case SPRAY_CALIBRATE:
    case SPRAY_DONE:
        jog_held(bench,io,now);
        return;
    case SPRAY_OPEN_FIRST:
    case SPRAY_CLOSE:
    case SPRAY_OPEN_TOP:
        if(settled) {
            bench->run_hz=0;
            if(bench->state==SPRAY_OPEN_FIRST) bench->state=SPRAY_GO_LOW;
            else if(bench->state==SPRAY_CLOSE) bench->state=SPRAY_ASCEND;
            else bench->state=SPRAY_RETURN;
            return;
        }
        if(!send_servo(bench,io,bench->state==SPRAY_CLOSE?bench->closed:bench->opened,now))
            spray_stop(bench,io,SPRAY_STOP_SERVO);
        return;
    case SPRAY_GO_LOW:
    case SPRAY_ASCEND:
    case SPRAY_RETURN: {
        const bool up=bench->state==SPRAY_ASCEND;
        const int32_t remaining=up?bench->high-bench->position:bench->position;
        if(remaining<0) {
            spray_stop(bench,io,SPRAY_STOP_POSITION);
            return;
        }
        if(remaining==0) {
            bench->pump=false;
            bench->state=up?SPRAY_OPEN_TOP:(bench->state==SPRAY_GO_LOW?SPRAY_CLOSE:SPRAY_DONE);
            return;
        }
        const uint16_t next=(uint16_t)(bench->run_hz+400u);
        bench->run_hz=next<bench->hz?next:bench->hz;
        const int16_t cap=bench->run_hz<bench->hz?64:128;
        const int16_t chunk=(int16_t)(remaining>cap?cap:remaining);
        if(move(bench,io,up?chunk:-chunk,bench->run_hz,now)) bench->pump=up && bench->wet;
        return;
    }
    default: return;
    }
}
