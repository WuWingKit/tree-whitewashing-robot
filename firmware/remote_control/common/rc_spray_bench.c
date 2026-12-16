#include "rc_spray_bench.h"
#include "rc_slide_limits.h"

#define SERVO_MIN 600
#define SERVO_MAX 2400
#define SERVO_SETTLE_MS 650u
#define SERVO_HOLD_MS 180u
#define SERVO_DEADLINE_MS 1800u
#define SPRAY_MIN_SPAN 16
#define SLIDE_GRACE_MS 250u
#define LIMIT_SEEK_MS 90000u

static uint8_t percent(uint8_t p) {return p?p:100;}
static bool valid_percent(uint8_t p) {return p==0 || p==50 || p==75 || p==100;}
bool spray_homing(const spray_bench_t *b) {
    return b->state>=SPRAY_SEEK_LOW && b->state<=SPRAY_HOME_LOW;
}
int32_t spray_work_end(const spray_bench_t *b) {
    return b->high*(int32_t)percent(b->work_percent)/100;
}
static uint16_t limit_flags(const spray_outputs_t *io) {return io->limits?io->limits():0;}

static bool optional_servo_position(uint16_t position) {
    return !position || (position>=SERVO_MIN && position<=SERVO_MAX);
}

static bool valid_slide_profile(const spray_profile_t *p) {
    return p->travel>=SPRAY_MIN_SPAN && p->travel<=RC_SPRAY_MAX_POSITION &&
           p->release_pulses<=RC_LIMIT_RELEASE_PULSES && p->release_pulses<=p->travel &&
           optional_servo_position(p->opened) && optional_servo_position(p->closed) &&
           (!p->opened || !p->closed || p->opened!=p->closed) && valid_percent(p->work_percent);
}

bool spray_slide_saved(const spray_bench_t *bench) {return valid_slide_profile(&bench->stored);}
bool spray_saved(const spray_bench_t *bench) {
    return spray_slide_saved(bench) && bench->stored.opened && bench->stored.closed;
}

static bool profile_matches(const spray_bench_t *bench) {
    return spray_slide_saved(bench) && bench->high==bench->stored.travel &&
           bench->opened==bench->stored.opened && bench->closed==bench->stored.closed &&
           bench->release_pulses==bench->stored.release_pulses &&
           bench->up_a==bench->stored.up_a && percent(bench->work_percent)==percent(bench->stored.work_percent);
}

bool spray_ready(const spray_bench_t *bench) {
    return bench->low_set && bench->position>=0 && bench->position<=bench->high &&
           spray_saved(bench) && profile_matches(bench);
}

static bool save_slide_profile(spray_bench_t *bench, const spray_outputs_t *io) {
    const spray_profile_t profile={bench->high,bench->opened,bench->closed,bench->up_a,percent(bench->work_percent),bench->release_pulses};
    if(!bench->low_set || bench->high<SPRAY_MIN_SPAN) return true;
    if(!valid_slide_profile(&profile)) {bench->reason=SPRAY_STOP_SAVE;return false;}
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

static bool save_profile(spray_bench_t *bench, const spray_outputs_t *io) {
    return !bench->opened || !bench->closed || save_slide_profile(bench,io);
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
    else if(spray_homing(bench) && now-bench->lease_at>=RC_SPRAY_MCU_TIMEOUT_MS)
        spray_stop(bench,io,SPRAY_STOP_LINK);
    else if(spray_homing(bench) && (int32_t)(now-bench->seek_end)>=0)
        spray_stop(bench,io,SPRAY_STOP_LIMIT_TIMEOUT);
    if((limit_flags(io)&3u)==3u && (running(bench) || spray_homing(bench)))
        spray_stop(bench,io,SPRAY_STOP_LIMIT_CONFLICT);
    if(now-bench->lease_at>=RC_SPRAY_MCU_TIMEOUT_MS) bench->hold_mode=0;
}

static bool move(spray_bench_t *bench, const spray_outputs_t *io,
                 int16_t delta, uint16_t hz, uint32_t now) {
    const uint32_t count=(uint32_t)(delta>0?delta:-delta);
    if(rc_slide_limits_blocked(limit_flags(io),delta>0)) {
        bench->hold_mode=0;
        return false;
    }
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
    case RC_SPRAY_RESET_CAL: /* legacy page's reset now also preserves the fixed claw limits */
    case RC_SPRAY_RESET_SLIDE:
        if(arg) return false;
        bench->release_pulses=0;bench->low_set=false;bench->position=bench->high=0;
        bench->reason=0;
        return true;
    case RC_SPRAY_WORK_PERCENT: {
        if((arg!=50 && arg!=75 && arg!=100) || !bench->low_set || bench->high<SPRAY_MIN_SPAN) return false;
        const uint8_t previous=bench->work_percent;
        bench->work_percent=(uint8_t)arg;
        if(save_slide_profile(bench,io)) return true;
        bench->work_percent=previous;
        return false;
    }
    case RC_SPRAY_AUTO_LIMITS:
        if(arg || !io->limits || !io->slide_completed || (limit_flags(io)&3u)==3u) return false;
        bench->up_a=false; /* B=UP, A=DOWN on the fitted NC limit hardware. */
        bench->pending_release=0;bench->low_set=false;bench->position=0;bench->measured=0;bench->seek_pulses=0;
        bench->seek_end=now+LIMIT_SEEK_MS;bench->reason=0;
        bench->state=SPRAY_SEEK_LOW;
        return true;
    case RC_SPRAY_DIRECTION:
        if(bench->low_set || bench->high || (arg!=0 && arg!=1) || (io->limits && arg!=0)) return false;
        bench->up_a=arg!=0;
        return true;
    case RC_SPRAY_JOG_RATE:
        if(arg<RC_SPRAY_MIN_HZ || arg>RC_SPRAY_JOG_MAX_HZ) return false;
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
        if(arg || bench->low_set || (io->limits && !(limit_flags(io)&RC_LIMIT_LOW_STABLE))) return false;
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
        return !arg && bench->low_set && bench->high>=SPRAY_MIN_SPAN &&
               ((bench->opened && bench->closed) || bench->reason==SPRAY_STOP_SAVE) &&
               save_slide_profile(bench,io);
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
            const uint16_t release=stored.release_pulses;
            *bench=(spray_bench_t){.state=SPRAY_CALIBRATE,.release_pulses=release};
            bench->stored=stored;
            bench->jog_hz=RC_SPRAY_DEFAULT_JOG_HZ;
            bench->servo=servo;
            bench->up_a=true;
            bench->work_percent=100;
            if(spray_slide_saved(bench)) {
                bench->up_a=stored.up_a;
                bench->high=stored.travel;
                bench->opened=stored.opened;
                bench->closed=stored.closed;
                bench->work_percent=percent(stored.work_percent);
            }
            if(io->limits) bench->up_a=false;
        }
        /* Explicitly reclaiming a finished bench must produce the same
         * entry ACK as a fresh session. Preserve its valid calibration. */
        if(bench->state==SPRAY_DONE)bench->state=SPRAY_CALIBRATE;
        bench->hold_mode=0;
        bench->lease_at=now;
        bench->last_command=bench->heartbeat_seq=command->seq;
        bench->result=RC_SPRAY_OK;
        return;
    }
    if(!spray_calibrating(bench) && !spray_homing(bench)) return;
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
    } else if(spray_homing(bench)) {
        return; /* only heartbeat/exit/STOP are accepted during limit seeking */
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
        if(!spray_homing(bench)) bench->state=SPRAY_CALIBRATE;
        bench->result=RC_SPRAY_OK;
    }
}

static void seek_phase(spray_bench_t *b,spray_state_t state,uint32_t now) {
    b->state=state;b->seek_pulses=0;b->seek_end=now+LIMIT_SEEK_MS;
}

static void home_tick(spray_bench_t *b,const spray_outputs_t *io,uint32_t now) {
    const uint16_t f=limit_flags(io);
    if((f&3u)==3u) {spray_stop(b,io,SPRAY_STOP_LIMIT_CONFLICT);return;}
    if(b->state==SPRAY_SEEK_LOW && (f&RC_LIMIT_LOW_STABLE)) {
        b->position=0;seek_phase(b,SPRAY_RELEASE_LOW,now);
    } else if(b->state==SPRAY_RELEASE_LOW && !(f&(RC_LIMIT_LOW_RAW|RC_LIMIT_LOW_STABLE|RC_LIMIT_DOWN_BLOCKED))) {
        b->pending_release=(uint16_t)b->seek_pulses;
        seek_phase(b,SPRAY_SEEK_HIGH,now);
    } else if(b->state==SPRAY_SEEK_HIGH && (f&RC_LIMIT_HIGH_STABLE)) {
        if(b->position<SPRAY_MIN_SPAN || b->position>RC_SPRAY_MAX_POSITION) {
            spray_stop(b,io,SPRAY_STOP_POSITION);return;
        }
        b->measured=b->position;seek_phase(b,SPRAY_HOME_LOW,now);
    } else if(b->state==SPRAY_HOME_LOW && (f&RC_LIMIT_LOW_STABLE)) {
        b->position=0;b->high=b->measured;b->low_set=true;
        b->state=SPRAY_CALIBRATE;
        b->release_pulses=b->pending_release;
        b->result=save_slide_profile(b,io)?RC_SPRAY_OK:RC_SPRAY_REJECTED;
        return;
    }
    const bool up=b->state==SPRAY_RELEASE_LOW || b->state==SPRAY_SEEK_HIGH;
    const int32_t max=b->state==SPRAY_RELEASE_LOW?RC_LIMIT_RELEASE_PULSES:RC_SPRAY_MAX_POSITION;
    if(b->seek_pulses>=max) {spray_stop(b,io,SPRAY_STOP_LIMIT_TIMEOUT);return;}
    if(rc_slide_limits_blocked(f,up)) return; /* wait for contact debounce */
    int32_t count=max-b->seek_pulses;
    if(count>128) count=128;
    (void)move(b,io,(int16_t)(up?count:-count),3600,now);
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
        const int16_t requested=bench->slide_delta;
        const uint16_t count=io->slide_completed?io->slide_completed():(uint16_t)(requested>0?requested:-requested);
        const uint16_t maximum=(uint16_t)(requested>0?requested:-requested);
        if(count>maximum || (slide==SPRAY_SLIDE_IDLE && count!=maximum)) {
            spray_stop(bench,io,SPRAY_STOP_SLIDE);return;
        }
        bench->position+=requested>0?(int32_t)count:-(int32_t)count;
        if(spray_homing(bench)) bench->seek_pulses+=count;
        bench->slide_delta=0;
        /* On the last timer period the counter can reach zero just before
         * the pin changes. Treat that contact exactly like a truncated
         * burst, without starting another pulse into a blocked direction. */
        const uint16_t flags=limit_flags(io);
        const bool at_boundary=slide==SPRAY_SLIDE_IDLE && running(bench) &&
            (flags&(requested>0?RC_LIMIT_HIGH_RAW:RC_LIMIT_LOW_RAW)) &&
            rc_slide_limits_blocked(flags,requested>0);
        if((slide==SPRAY_SLIDE_LIMIT || at_boundary) && !spray_homing(bench)) {
            bench->hold_mode=0;
            if(running(bench)) {
                const bool low=requested<0 && (flags&RC_LIMIT_DOWN_BLOCKED);
                const bool high=requested>0 && (flags&RC_LIMIT_UP_BLOCKED);
                /* Expected end contact may differ by at most one chunk because
                 * there is no position encoder. Never continue a pump after a hit. */
                if(low && bench->position<=128 && bench->position>=-128) bench->position=0;
                else if(high && spray_work_end(bench)==bench->high && bench->high-bench->position<=128 &&
                        bench->position<=bench->high+128) bench->position=bench->high;
                else {spray_stop(bench,io,SPRAY_STOP_LIMIT);return;}
                bench->pump=false;
            }
        }
    }
    if(spray_homing(bench)) {home_tick(bench,io,now);return;}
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
        const int32_t remaining=up?spray_work_end(bench)-bench->position:bench->position;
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
        else if(bench->state!=SPRAY_FAULT) spray_stop(bench,io,SPRAY_STOP_LIMIT);
        return;
    }
    default: return;
    }
}
