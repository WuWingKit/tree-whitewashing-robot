/* Supervised single right-side trunk, calibrated 25 mm target. */
#pragma once
#include "rc_tree_align_preview.h"
#define TREE_DEMO_PWM 200
#define TREE_DEMO_RUN_MS 1000u
#include "rc_visual_center.h"
#define TREE_BAND ((int)RC_VISUAL_CENTER_BAND_PERMILLE)
/* ToF publishes 3 mm bins. Add one usable bin at each end (was 120..138). */
#define TREE_WORK_TOF_MIN_MM 117
#define TREE_WORK_TOF_MAX_MM 141
enum tree_phase { IDLE, OPENING, OBSERVE, CREEP, VERIFY, COATING,
                  DEPART, PASSING, PARKING, COMPLETE, ABORTED, FRONT, SEEK, MEASURE, TRANSFER, DEMO_BACK, DEMO_READY, DEMO_APPROACH, DEMO_TRIM, DEMO_TRIM_WAIT, DEMO_FRONT, DEMO_SLOW };
enum tree_error { T_OK, T_PRECHECK, T_LINK, T_WHEEL, T_RANGE, T_CAMERA, T_MISSED,
                  T_DEPTH, T_SPRAY, T_TAIL, T_TIMEOUT, T_STOP, T_BASE, T_CORRECTION, T_FRAME_EXPIRED, T_RETURN_LOW, T_LOW_EARLY, T_START_LOW, T_DEMO_TIMEOUT, T_STATIONARY_OFFSET };
typedef struct {
    uint16_t seq;
    int16_t mm,status;
    uint32_t at;
    bool seen;
} tree_range_t;
static tree_range_t probe[3];
static struct tree_session {
    enum tree_phase phase;
    enum tree_error error;
    uint32_t start, since, link, depart_at, done_at, zero, frame_at;
    uint16_t seq, frame, checked, range_seq, scale, goal, before, station;
    int16_t offset;
    int32_t travel[4];
    unsigned frames, ranges;
    int shift, origin;
    rc_align_samples_t front_samples;
    uint32_t gap_at, edge_at;
    bool waiting, slow, edge_near;
    uint16_t demo_ms[3],demo_pwm[3],trim_ms;
    uint32_t trim_at;
    int16_t trim_pwm;
    unsigned trim_count;
    bool demo_return, fixed_base, dual;
    uint32_t front_drive_at;
    int16_t first_x;
    unsigned clear_frames;
    unsigned last_error, non_improving;
    bool route, acquired, demo, preparing;
    bool moving, released, have_frame, settled;
} tree;
/* Free rolling reference (mod 65536). Each unit = 1/4 mean encoder edge. */
static uint16_t roll_sum;
static bool tree_active(void);
/* Three consecutive config frames belong to exactly one next start frame. */
static struct {uint16_t ms[3],pwm[3],seq;uint32_t at;unsigned count;} demo_config;
static bool demo_front(void){return tree.phase==DEMO_FRONT || tree.phase==DEMO_SLOW;}
static bool tree_demo_openloop(void){return tree.demo &&
    (demo_front() || tree.phase==DEPART || tree.phase==DEMO_BACK || tree.phase==DEMO_APPROACH || tree.phase==DEMO_TRIM);}
static void tree_demo_config(const rc_frame_t *f,uint32_t now){
    const unsigned part=(unsigned)(f->type-RC_DEMO_EXIT);
    if(part>2)return;
    if(!part)demo_config.count=0;
    if(tree_active() || control.armed || control.estop || spray.state!=SPRAY_CALIBRATE ||
       spray.pump || spray.slide_delta || spray.servo_pending ||
       part!=demo_config.count || (part && ((uint16_t)(demo_config.seq+1u)!=f->seq || now-demo_config.at>=1000u)) ||
       f->left<(part==2?100:0) || f->left>10000 || f->right<10 || f->right>RC_MAX_DUTY){
        demo_config.count=0;return;
    }
    demo_config.ms[part]=(uint16_t)f->left;demo_config.pwm[part]=(uint16_t)f->right;
    demo_config.seq=f->seq;demo_config.at=now;++demo_config.count;
}
static bool tree_active(void) {return (tree.phase>=OPENING && tree.phase<=PARKING) || (tree.phase>=FRONT && tree.phase<=DEMO_SLOW);}
static uint16_t tree_mm(void) {
    int32_t sum=0;
    for(unsigned j=0;j<4;j++) sum+=tree.travel[j];
    return (sum>0 && tree.scale)?(uint16_t)((sum*25)/tree.scale):0;
}
static void tree_abort(enum tree_error error,uint32_t now) {
    rc_control_stop(&control,now);
    /* Preserve a more specific existing spray fault. The tree status carries
     * the mission-specific detail, even for legacy bench displays. */
    spray_stop_reason_t reason=SPRAY_STOP_POSITION;
    if(error==T_STOP)reason=SPRAY_STOP_OPERATOR;
    else if(error==T_LINK)reason=SPRAY_STOP_LINK;
    else if(control.estop)reason=SPRAY_STOP_ESTOP;
    else if(error==T_TIMEOUT)reason=SPRAY_STOP_CYCLE_DEADLINE;
    else if(error==T_BASE || error==T_RETURN_LOW || error==T_LOW_EARLY || error==T_START_LOW)reason=SPRAY_STOP_LIMIT;
    else if(error==T_SPRAY)reason=SPRAY_STOP_SERVO;
    spray_stop(&spray,&spray_io,reason);
    spray.work_percent=spray.stored.work_percent;
    tree.phase=ABORTED;tree.error=error;tree.moving=false;
}
static void tree_phase_set(enum tree_phase phase,uint32_t now) {
    tree.phase=phase;tree.since=now;tree.checked=tree.frame;
    tree.frames=tree.ranges=0;tree.range_seq=probe[0].seq;
    tree.settled=false;tree.waiting=false;
}
static bool tree_quiet(void) {
    for(unsigned j=0;j<4;j++) if(wheel_cps[j])return false;
    return true;
}
static void tree_edges(uint32_t now,uint32_t elapsed,uint8_t overflow) {
    for(unsigned j=0;j<4;j++)roll_sum=(uint16_t)(roll_sum+wheel_last_edges(j));
    if(!tree_active())return;
    /* The bounded video departure is open loop. Counts remain telemetry. */
    if(tree.demo && !tree.fixed_base && (tree_demo_openloop() || tree.phase==DEMO_READY || tree.phase==DEMO_TRIM_WAIT || tree.phase==PASSING || tree.phase==PARKING)){
        for(unsigned j=0;j<4;j++)tree.travel[j]+=wheel_last_edges(j);
        return;
    }
    if(tree.demo && !tree.scale){
        /* No wheel conversion in timed filming. Require quiet wheels during alignment and spray. */
        if(overflow || elapsed>150u || !tree_quiet())tree_abort(T_WHEEL,now);
        return;
    }
    if(overflow || elapsed>150u){tree_abort(T_WHEEL,now);return;}
    int32_t min_edge=0,max_edge=0;
    for(unsigned j=0;j<4;j++) {
        const int32_t n=wheel_last_edges(j);
        /* Compare against 60 mm/s, allowing two counts of quantization. */
        if(n < -1 || n>100 || (tree.moving && n*100000 > (int32_t)tree.scale*60*(int32_t)elapsed+200000)){tree_abort(T_WHEEL,now);return;}
        const int32_t x=(tree.travel[j]+=n);
        if(!j || x<min_edge)min_edge=x;
        if(!j || x>max_edge)max_edge=x;
    }
    /* Wheel pairs on each side must agree even during a differential turn. */
    for(unsigned j=0;j<4;j++)for(unsigned k=0;k<4;k++){
        if(motor_sides[j]==motor_sides[k] && (tree.travel[j]-tree.travel[k])*100>tree.scale*12){
            tree_abort(T_WHEEL,now);return;
        }
    }
    if((max_edge-min_edge)*100>tree.scale*(tree.phase==TRANSFER?90:12) || min_edge < -2 ||
       ((tree.phase==COATING || tree.phase==OPENING) && !tree_quiet()))
        tree_abort(T_WHEEL,now);
}
static void tree_read(unsigned id,int16_t mm,int16_t status,uint16_t seq,uint32_t now) {
    tree_range_t *p=&probe[id];
    if(!p->seen || p->seq!=seq)*p=(tree_range_t){seq,mm,status,now,true};
}
static bool tree_probes(uint32_t now) {
    if(tree.demo){
        if(tree.phase>=COATING && tree.phase<=PARKING)return true;
        const tree_range_t *p=&probe[0];
        return p->seen && now-p->at<500u && (p->status==0 || p->status==7) &&
               (p->status || (p->mm>=20 && p->mm<=765));
    }
    const unsigned first=(tree.phase==COATING || tree.phase==DEPART)?1u:0u;
    for(unsigned j=first;j<3;j++){
        const tree_range_t *p=&probe[j];
        if(!p->seen || now-p->at>=500u || (p->status!=0 && p->status!=7) ||
           (!p->status && (p->mm<20 || p->mm>765)))return false;
    }
    return true;
}
static bool bottom(uint16_t limits){return (limits&63u)==(RC_LIMIT_LOW_RAW|RC_LIMIT_LOW_STABLE|RC_LIMIT_DOWN_BLOCKED);}
static bool empty_side(unsigned j) {return probe[j].status==7 || probe[j].mm>=250;}
static void tree_begin(const rc_frame_t *f,uint32_t now) {
    /* Bits 0..10 carry encoder ticks/100 mm. Bits 11..12 index legacy speed or job travel.
       Bit 13 selects the front-camera approach. Older controllers reject it. */
    const uint16_t scale=(uint16_t)f->right&2047u;
    const bool configured=f->type==RC_DEMO_JOB || f->type==RC_DEMO_PREPARE;
    const bool demo=f->type==RC_TREE_DEMO_JOB || configured;
    const bool custom=f->type==RC_TREE_JOB || demo;
    const bool wet=custom?((f->right&16384)!=0):f->left==RC_TREE_WET;
    const unsigned fraction=((uint16_t)f->right>>11)&3u;
    const int16_t hz=custom?f->left:(int16_t)(3600+1200*(((uint16_t)f->right>>11)&3u));
    spray.last_command=f->seq;spray.result=RC_SPRAY_REJECTED;
    tree.phase=ABORTED;tree.error=T_PRECHECK;tree.demo=false;
    const bool timed=configured && !scale;
    /* Bit 13 on a staged, timed job requests the front camera only AFTER backing up.
       Legacy STM32 rejects the bit rather than driving the single-camera route. */
    const bool dual=timed && f->type==RC_DEMO_PREPARE && (f->right&8192);
    const bool config_ok=demo_config.count==3 && now-demo_config.at<1000u &&
                         (uint16_t)(demo_config.seq+1u)==f->seq;
    demo_config.count=0;
    if(configured && !config_ok)return;
    if(timed && f->type==RC_DEMO_JOB && (demo_config.ms[0] || demo_config.ms[1]))return;
    if(spray.state!=SPRAY_CALIBRATE || now-spray.lease_at>=RC_SPRAY_MCU_TIMEOUT_MS ||
       !spray_saved(&spray) || spray.slide_delta || spray.servo_pending || spray.hold_mode ||
       spray.up_a || !bottom(spray_io.limits()) || !tree_quiet() || wheel_fault ||
       f->right<0 || (custom?(!fraction || hz<RC_SPRAY_MIN_HZ || hz>RC_SPRAY_MAX_HZ):f->right>16336) || (!timed && (scale<80 || scale>2000)) || (demo?(!dual && (f->right&8192)!=0):
          (!tree_probes(now) || !empty_side(1) || !empty_side(2))))return;
    spray.position=0;spray.low_set=true;
    if(!spray_ready(&spray))return;
    spray.last_command=(uint16_t)(f->seq-1u);
    const rc_frame_t run={RC_SPRAY,f->seq,wet?RC_SPRAY_AUTO_WET:RC_SPRAY_AUTO_DRY,hz};
    spray_command(&spray,&spray_io,&run,servo_position,now);
    if(spray.state!=SPRAY_OPEN_FIRST)return;
    /* Apply only to this run, after the saved profile was validated. */
    if(custom)spray.work_percent=(uint8_t)(25u+25u*fraction);
    tree=(struct tree_session){.phase=OPENING,.demo=demo,.dual=dual,.route=!demo && (f->right&8192)!=0,.scale=scale,.seq=f->seq,
             .start=now,.since=now,.link=now,.offset=999};
    tree.preparing=f->type==RC_DEMO_PREPARE;
    for(unsigned j=0;j<3;j++){
        tree.demo_ms[j]=configured?demo_config.ms[j]:(j==2?3000:TREE_DEMO_RUN_MS);
        tree.demo_pwm[j]=configured?demo_config.pwm[j]:TREE_DEMO_PWM;
    }
    /* A zero scale explicitly forbids encoder-distance creep. A direct film
       with no exit may never arm the base, even for a small alignment error. */
    tree.fixed_base=timed && !tree.preparing;
    spray.cycle_end+=tree.preparing?190000u:tree.route?105000u:30000u;
}
/* Distinct wire ranges prevent a delayed front image from ever qualifying
 * as a centered work image. 998 = decoded, empty work view; -498 = left clip. */
static void tree_receive(const rc_frame_t *f,uint32_t now) {
    if(f->type==RC_STOP){tree_abort(T_STOP,now);return;}
    if(f->type==RC_DEMO_GO){
        if(tree.phase==DEMO_READY && !f->left && !f->right && tree_quiet() &&
           (int16_t)(f->seq-tree.seq)>0 && now-tree.link<350u){
            tree.seq=f->seq;tree.link=now;tree.have_frame=false;tree.offset=997;tree.demo_return=true;
            for(unsigned j=0;j<4;j++)tree.travel[j]=0;
            tree_phase_set(tree.dual?DEMO_FRONT:DEMO_APPROACH,now);
        }
        return;
    }
    if((f->type!=RC_TREE_FRAME && f->type!=RC_TREE_PARKED && f->type!=RC_TREE_SLOW) ||
       (int16_t)(f->seq-tree.seq)<=0)return;
    if(now-tree.link>=350u){tree_abort(T_LINK,now);return;}
    tree.link=now;tree.seq=f->seq;
    if(tree.phase==DEMO_BACK || tree.phase==DEMO_READY)return;
    /* During the latched cycle packets only supervise the live link. */
    if((tree.phase>=COATING && tree.phase<=PARKING) || tree.phase==SEEK)return;
    if((tree.phase==VERIFY || tree.phase==DEMO_TRIM_WAIT)!=(f->type==RC_TREE_PARKED))return;
    const bool front=demo_front() || (tree.route && (tree.phase==OPENING || tree.phase==FRONT));
    int x=f->left;
    if(x==997){tree.offset=997;return;} /* live link, expired image */
    if(front && x>=1500 && x<=2500)x-=2000;
    else if(front && x==2998)x=998;
    else if(front || (x!=998 && (x < -498 || x>498)))x=999;
    if(x==999){tree.offset=999;tree.edge_near=false;return;}
    tree.slow=f->type==RC_TREE_SLOW;
    if(!tree.have_frame || (int16_t)((uint16_t)f->right-tree.frame)>0){
        tree.have_frame=true;tree.frame=(uint16_t)f->right;tree.offset=(int16_t)x;tree.frame_at=now;
        if(tree.phase==FRONT && x!=998){
            // A nearby echo can arrive one camera sample before the edge.
            tree.edge_near=x>=250;
            tree.edge_at=now;
        }
    }
}
static void tree_brake(uint32_t now) {
    rc_control_stop(&control,now);tree.moving=false;
}
static void tree_demo_drive(uint32_t now,int16_t pwm){
    if(tree.fixed_base){tree_abort(T_PRECHECK,now);return;}
    if(!tree.moving){
        const rc_frame_t arm={RC_ARM,tree.seq,0,0};
        if(!rc_control_command(&control,&arm,now)){tree_abort(T_WHEEL,now);return;}
        tree.moving=true;
    }
    const rc_frame_t drive={RC_DRIVE,tree.seq,pwm,pwm};
    if(!rc_control_command(&control,&drive,now))tree_abort(T_WHEEL,now);
}
static void tree_trim_begin(uint32_t now){
    tree_brake(now);
    if(!tree.trim_at)tree.trim_at=now;
    tree.have_frame=false;tree.offset=997;
    tree_phase_set(DEMO_TRIM_WAIT,now);
}
static void tree_return_verify(uint32_t now){
    tree_brake(now);
    for(unsigned j=0;j<4;j++)tree.travel[j]=0;
    tree.station=tree.before=0;tree.start=now;
    /* The parked exposure has already passed the stop/capture gate.
       Require two NEW ranges; a contrary image still invalidates the lock. */
    tree_phase_set(VERIFY,now);tree.frames=1;
}
static int16_t tree_request(int speed){
    int request=speed*tree.scale*RC_MAX_DUTY/(100*ROBOT_WHEEL_FULL_SCALE_CPS);
    if(request<1)request=1;
    if(request>330)request=330;
    return (int16_t)request;
}
static void tree_move(uint32_t now,int speed,int bias) {
    if(!tree.moving) {
        const rc_frame_t arm={RC_ARM,tree.seq,0,0};
        if(!rc_control_command(&control,&arm,now)){tree_abort(T_WHEEL,now);return;}
        tree.moving=true;
    }
    const rc_frame_t drive={RC_DRIVE,tree.seq,tree_request(speed+bias),tree_request(speed-bias)};
    if(!rc_control_command(&control,&drive,now))tree_abort(T_WHEEL,now);
}
static void tree_drive(uint32_t now) {tree_move(now,tree.phase==CREEP?15:25,0);}
static int tree_abs(int x){return x<0?-x:x;}
static int tree_diff(void){
    int32_t sum=0;
    for(unsigned j=0;j<4;j++)sum+=motor_sides[j]?-tree.travel[j]:tree.travel[j];
    return (int)(sum*50/tree.scale);
}
static bool tree_image(uint32_t now){
    return tree.have_frame && tree.offset!=997 && tree.offset!=999 && now-tree.frame_at<500u;
}
/* On a stream gap brake once. Only a different sequence can recover it.
 * Repeated packets and a healthy serial link cannot refresh a frozen image. */
static bool tree_wait_image(uint32_t now){
    const bool missing=tree.offset==999 ||
        (tree.phase==FRONT && tree.offset==998) ||
        (tree.phase==TRANSFER && tree.acquired && (tree.offset==998 || tree.offset==-498));
    if(tree.waiting && now-tree.gap_at>=3000u){
        tree_abort(missing?T_CAMERA:T_FRAME_EXPIRED,now);return true;
    }
    if(missing || !tree_image(now)){
        if(!tree.waiting){
            tree_brake(now);tree.gap_at=now;tree.waiting=true;
        }
        return true;
    }
    if(tree.waiting && !tree_quiet())return true;
    tree.waiting=false;return false;
}
static void tree_ingress(uint32_t now,unsigned d,uint32_t elapsed) {
    const bool echo=!empty_side(1);
    if(echo && (probe[1].mm<165 || probe[1].mm>225)){tree_abort(T_DEPTH,now);return;}
    if(((tree.phase==FRONT && !echo) || tree.phase==TRANSFER) && tree_wait_image(now))return;
    if(tree.phase==FRONT || tree.phase==SEEK){
        if(echo){
            tree_brake(now);
            if(tree.phase!=SEEK && !(tree.frames && tree.edge_near && now-tree.edge_at<500u)){
                tree_abort(T_MISSED,now);return;
            }
            tree_phase_set(MEASURE,now);tree.range_seq=probe[1].seq;
            /* Front/work cameras use independent frames[slot] counters. */
            tree.have_frame=false;tree.offset=999;return;
        }
        /* Once the pipe is at the edge, front vision has completed its job.
         * Keep the existing ToF, travel, encoder and time bounds. */
        if(tree.phase==FRONT){
            if(d>=600u || elapsed>23000u){tree_abort(T_TIMEOUT,now);return;}
            if(tree.checked!=tree.frame){
                tree.checked=tree.frame;
                if(tree.offset<0){tree_abort(T_CAMERA,now);return;}
                tree.frames=1;
                // A single right-edge observation hands off to the front ToF.
                // No extra edge motion or disappearing-frame test is needed.
                if(tree.offset>=300){
                    tree.station=(uint16_t)d;tree_phase_set(SEEK,now);
                }
            }
            if(tree.phase==FRONT && !tree.frames)return;
        } else if(d-tree.station>520u || elapsed>32000u){tree_abort(T_TIMEOUT,now);return;}
        tree_move(now,tree.phase==FRONT?(tree.slow?10:32):18,0);return;
    }
    if(tree.phase==MEASURE){
        if(elapsed>5500u){tree_abort(tree_image(now)?T_RANGE:(tree.offset==999?T_CAMERA:T_FRAME_EXPIRED),now);return;}
        if(!tree_quiet() || elapsed<350u){
            tree.front_samples.count=0;tree.range_seq=probe[1].seq;
            if(elapsed>1200u)tree_abort(T_WHEEL,now);
            return;
        }
        rc_align_samples_t *samples=&tree.front_samples;
        if(tree.range_seq!=probe[1].seq){
            tree.range_seq=probe[1].seq;
            rc_align_sample(samples,now,probe[1].seq,probe[1].at,probe[1].mm,echo);
        }
        /* Same three-sample median and two-arc feasibility as /tree-align/.
         * 110 mm between stations, reserve 26 mm for final visual centering. */
        const rc_align_plan_t plan=rc_align_preview(samples,now,25,0,110,26,185);
        if(plan.decision==RC_ALIGN_NEED_DATA)return;
        for(unsigned j=0;j<3;j++)for(unsigned k=0;k<3;k++)
            if(samples->mm[j]-samples->mm[k]>6)return;
        if(plan.decision==RC_ALIGN_REENTER){tree_abort(T_CORRECTION,now);return;}
        if(tree_image(now)){
            /* Avoid attempting full lateral correction on a skid-steer base. */
            int error=(int)plan.median_mm-195;
            tree.shift=plan.decision==RC_ALIGN_IN_BAND?0:(error>0?error-3:error+3);
            if(tree.shift>5)tree.shift=5;
            if(tree.shift< -5)tree.shift=-5;
            tree.station=(uint16_t)d;tree.origin=tree_diff();
            tree_phase_set(TRANSFER,now);
        }
        return;
    }
    /* Two shallow, opposing arcs over 84 mm. Effective track ~252 mm,
     * peak wheel difference 4*track*shift/L. Follow the triangular wheel
     * difference with encoder feedback. Final depth always requires ToF0. */
    if(d<tree.station || d-tree.station>170u || elapsed>12500u){tree_abort(T_TIMEOUT,now);return;}
    const int s=(int)(d-tree.station);
    const int diff=tree_diff()-tree.origin;
    const int ramp=s<42?s:s<84?84-s:0;
    const int delta=tree.shift*12*ramp/42-diff;
    if(tree_abs(delta)>14 || (s>=90 && tree_abs(diff)>7)){
        tree_abort(T_CORRECTION,now);return;
    }
    if(echo && s>100){tree_abort(T_RANGE,now);return;}
    // Brake for the work station even if the pipe has not yet appeared
    // in the delayed work image. Only a post-stop observation may proceed.
    if(!echo && tree_abs(diff)<=7 && s>=84 && (tree.offset==998 || tree.offset==-498)){
        tree_brake(now);tree.station=(uint16_t)d;tree_phase_set(OBSERVE,now);return;
    }
    if(tree.offset!=998 && tree.offset!=-498){
        tree.acquired=true;
        if(tree.offset>TREE_BAND){tree_abort(T_MISSED,now);return;}
        if(!echo && (s>=84 || (!tree.shift && (s>=65 || tree.offset>=-65))) && tree_abs(diff)<=7){
            tree_brake(now);tree.station=(uint16_t)d;tree_phase_set(OBSERVE,now);return;
        }
        if(tree.offset>=-65){tree_abort(T_CORRECTION,now);return;}
    }
    if(!probe[0].status && probe[0].mm<=TREE_WORK_TOF_MAX_MM && tree.offset==998){
        tree_brake(now);
        if(echo || (tree.shift && s<84) || tree_abs(diff)>7){tree_abort(T_CORRECTION,now);return;}
        tree.station=(uint16_t)d;tree_phase_set(OBSERVE,now);return;
    }
    int bias=(s<84?(s<42?1:-1)*tree.shift*18/7:0)+delta/2;
    if(bias>15)bias=15;
    if(bias< -15)bias=-15;
    /* Difference slope is 2*bias/speed. Clamp to forward-only arcs. */
    if(tree.slow){
        /* Scale both wheel requests together to retain the arc radius. */
        tree_move(now,10,bias*10/18);
    } else tree_move(now,18,bias);
}
/* Timed filming: keep the existing slow correction, even after a camera handoff. */
static int16_t demo_creep_pwm(void){
    const unsigned pwm=tree.demo_pwm[2]*3u/5u;
    return (int16_t)(pwm>200u?200u:pwm<10u?10u:pwm);
}
static void demo_front_tick(uint32_t now){
    /* Bound the front leg separately. A camera stall never extends motion. */
    if(tree.front_drive_at && now-tree.front_drive_at>=tree.demo_ms[2]){
        tree_abort(T_TIMEOUT,now);return;
    }
    if(!tree.front_drive_at && now-tree.since>=5000u){tree_abort(T_CAMERA,now);return;}
    if(tree_wait_image(now)){
        if(!tree.front_drive_at)tree.frames=0;
        return;
    }
    /* A fresh stream can initially show an empty frame. Do not drive,
       and give the detector a bounded chance to find the right-hand pipe. */
    if(!tree.front_drive_at && (tree.offset==998 || tree.offset<0)){
        tree.frames=0;tree.checked=tree.frame;return;
    }
    if(tree.offset==998){
        if(tree.moving)tree_brake(now);
        /* Only decoded, distinct empty images AFTER a right edge qualify.
           An ambiguous frame or a transport timeout is never an exit. */
        if(!tree.edge_near || now-tree.edge_at>=1600u){tree_abort(T_CAMERA,now);return;}
        if(tree.frame!=tree.checked){tree.checked=tree.frame;++tree.clear_frames;}
        if(tree.clear_frames>=2 && tree_quiet()){
            tree.have_frame=tree.acquired=tree.edge_near=false;tree.offset=997;
            tree_phase_set(DEMO_APPROACH,now);
        }
        return;
    }
    if(tree.offset<0){tree_abort(T_CAMERA,now);return;}
    if(tree.frame!=tree.checked || !tree.frames){
        tree.checked=tree.frame;tree.clear_frames=0;
        if(!tree.frames)tree.first_x=tree.offset;
        ++tree.frames;
        if(tree.offset>=220 && tree.phase==DEMO_FRONT)tree.phase=DEMO_SLOW;
        tree.edge_near=tree.frames>=2 && tree.offset>=300 &&
            (tree.offset>=tree.first_x+30 || tree.offset>=400);
        tree.edge_at=now;
    }
    if(tree.frames<2)return;
    if(!tree.front_drive_at)tree.front_drive_at=now;
    tree_demo_drive(now,(tree.phase==DEMO_SLOW || tree.slow)?demo_creep_pwm():(int16_t)tree.demo_pwm[2]);
}
static void tree_tick(uint32_t now) {
    const uint16_t flags=spray_io.limits();
    const unsigned d=tree_mm();
    const uint32_t elapsed=now-tree.since;
    if(control.estop || spray.state==SPRAY_FAULT || (flags&3u)==3u){tree_abort(T_SPRAY,now);return;}
    if(now-tree.link>=350u){tree_abort(T_LINK,now);return;}
    if(wheel_fault || (tree.moving && (!control.armed || now-control.last_drive>=RC_TIMEOUT_MS))){
        tree_abort(T_WHEEL,now);return;
    }
    if(tree.moving && (spray.pump || spray.servo_pending || servo_last_sent!=spray.opened)){
        tree_abort(T_SPRAY,now);return;
    }
    if(tree.demo && tree.phase>=DEMO_BACK && tree.phase<=DEMO_SLOW){
        if(!bottom(flags) || spray.pump || spray.servo_pending ||
           spray.servo!=spray.opened || servo_last_sent!=spray.opened){tree_abort(T_PRECHECK,now);return;}
        if(demo_front()){demo_front_tick(now);return;}
        if(tree.phase==DEMO_READY){
            if(elapsed>120000u)tree_abort(T_DEMO_TIMEOUT,now);
            return;
        }
        if(tree.phase==DEMO_BACK){
            if(elapsed>=350u+tree.demo_ms[1]){
                tree_brake(now);tree_phase_set(DEMO_READY,now);return;
            }
            if(elapsed>=350u)tree_demo_drive(now,(int16_t)-(int)tree.demo_pwm[1]);
            return;
        }
        /* A bounded pulse is followed by a new post-stop exposure. Never
         * keep steering from an old frame or reverse while still rolling. */
        if(tree.trim_at && now-tree.trim_at>=25000u){tree_abort(T_CORRECTION,now);return;}
        if(tree.phase==DEMO_TRIM){
            if(elapsed>=tree.trim_ms){tree_trim_begin(now);return;}
            tree_demo_drive(now,tree.trim_pwm);return;
        }
        if(tree.phase==DEMO_TRIM_WAIT){
            if(elapsed>=3000u){tree_abort(!tree_image(now) || tree.offset==997?T_FRAME_EXPIRED:T_CAMERA,now);return;}
            if(!tree_quiet()){tree.settled=false;tree.checked=tree.frame;return;}
            if(!tree.settled){tree.zero=now;tree.settled=true;}
            if(now-tree.zero<250u){tree.checked=tree.frame;return;}
            if(!tree_image(now) || tree.offset==998 || tree.offset==-498 || tree.frame==tree.checked)return;
            tree.checked=tree.frame;
            const unsigned error=(unsigned)tree_abs(tree.offset);
            if(error<=RC_VISUAL_CENTER_BAND_PERMILLE){tree_return_verify(now);return;}
            if(tree.trim_count>=12u){tree_abort(T_CORRECTION,now);return;}
            const bool reverse=tree.trim_count && ((tree.trim_pwm>0)!=(tree.offset<0));
            if(tree.trim_count && error+5u>=tree.last_error)++tree.non_improving;
            else tree.non_improving=0;
            if(tree.non_improving>=3u){tree_abort(T_CORRECTION,now);return;}
            tree.last_error=error;++tree.trim_count;
            const int pwm=tree.dual?demo_creep_pwm():tree.demo_pwm[2]>200u?200:(int)tree.demo_pwm[2];
            tree.trim_pwm=(int16_t)(tree.offset<0?pwm:-pwm);
            /* Shorten a reversal or a near-centre pulse to avoid hunting. */
            tree.trim_ms=(uint16_t)(reverse?120u:error>130u?280u:error>80u?200u:140u);
            tree_phase_set(DEMO_TRIM,now);return;
        }
        /* Wait stationary for the first decoded work image. Do not spend
           travel time on USB re-enumeration, or drive on late front frames. */
        if(tree.dual && !tree.settled){
            if(tree_wait_image(now))return;
            if(!tree_quiet())return;
            tree.settled=true;tree.since=now;return;
        }
        if(elapsed>=350u+tree.demo_ms[2]){tree_trim_begin(now);return;}
        if(elapsed<350u)return;
        if(tree_wait_image(now))return;
        if(tree.offset!=998 && tree.offset!=-498)tree.acquired=true;
        else if(tree.acquired){tree_trim_begin(now);return;}
        if(tree.offset!=998 && tree.offset!=-498 && tree_abs(tree.offset)<=140){
            tree_trim_begin(now);return;
        }
        /* Positive error has passed the station: reverse in short pulses. */
        if(tree.offset!=998 && tree.offset!=-498 && tree.offset>0){tree_trim_begin(now);return;}
        /* Coarse return may be faster than trim. With delayed vision use
         * only the trim speed until a current frame arrives. */
        tree_demo_drive(now,tree.dual?demo_creep_pwm():(int16_t)(tree.slow && tree.demo_pwm[2]>200u?200u:tree.demo_pwm[2]));return;
    }
    /* Stop consulting target geometry after commit. On departure we
     * need only the side probes, never the elevated work sensor. */
    if((tree.phase<COATING || tree.phase==DEPART || tree.phase>=FRONT) && !tree_probes(now)){tree_abort(T_RANGE,now);return;}
    const bool ingress=tree.phase>=FRONT && tree.phase<=TRANSFER;
    if((tree.phase<=VERIFY || ingress) && spray.state==SPRAY_GO_LOW &&
       (spray.servo!=spray.opened || servo_last_sent!=spray.opened || spray.pump)){
        tree_abort(T_SPRAY,now);return;
    }
    if((tree.phase<=VERIFY || ingress || (tree.phase==COATING && spray.state==SPRAY_CLOSE)) && !bottom(flags)){
        tree_abort(T_START_LOW,now);return;
    }
    if((tree.phase<=VERIFY || ingress) && ((!tree.demo && ((!ingress && !empty_side(1)) || !empty_side(2))) ||
       (!probe[0].status && probe[0].mm<TREE_WORK_TOF_MIN_MM))){tree_abort(T_DEPTH,now);return;}
    if(ingress){tree_ingress(now,d,elapsed);return;}
    if(tree.phase<=VERIFY && (now-tree.start>(tree.route?100000u:25000u) || d>tree.station+85u)){tree_abort(T_TIMEOUT,now);return;}
    if(tree.phase==OPENING) {
        if(spray.state==SPRAY_OPEN_FIRST)spray_tick(&spray,&spray_io,false,now);
        if(spray.state==SPRAY_GO_LOW && elapsed>=1000u)tree_phase_set(tree.route?FRONT:OBSERVE,now);
        return;
    }
    if(tree.phase==CREEP){
        /* One encoder-bounded correction, then a new stationary observation.
         * A delayed camera cannot repeatedly restart or extend this move. */
        if(d>=tree.goal || (tree_image(now) && tree.offset>=-TREE_BAND && tree.offset<=TREE_BAND)){
            tree_brake(now);tree_phase_set(OBSERVE,now);
        } else if(elapsed>1800u)tree_abort(T_WHEEL,now);
        else if(tree_image(now) && tree.offset!=998 && tree.offset>TREE_BAND)tree_abort(T_MISSED,now);
        else tree_drive(now);
        return;
    }
    if(tree.phase==OBSERVE){
        if(!tree_quiet())tree.settled=false;
        else if(!tree.settled){tree.settled=true;tree.zero=now;}
        if(elapsed>1600u){tree_abort(T_WHEEL,now);return;}
        if(tree.settled && now-tree.zero>=250u){
            tree_phase_set(VERIFY,now);
            tree.offset=997;
        }
        return;
    }
    if(tree.phase==VERIFY){
        if(!tree_quiet()){tree_abort(T_WHEEL,now);return;}
        if(elapsed>=5000u){
            tree_abort(tree.frames?T_DEPTH:(tree.offset==997?T_FRAME_EXPIRED:T_CAMERA),now);return;
        }
        /* Collect range independently of image rate. A repeated range cannot
         * qualify. Discard a lock if a new, contradictory observation arrives. */
        const bool depth=!probe[0].status && probe[0].mm>=TREE_WORK_TOF_MIN_MM && probe[0].mm<=TREE_WORK_TOF_MAX_MM;
        if(probe[0].seq!=tree.range_seq){
            tree.range_seq=probe[0].seq;
            tree.ranges=depth?tree.ranges+1u:0;
        }
        if(tree.offset==999 || tree.offset==998 || tree.offset==-498)tree.frames=0;
        if(tree_image(now) && tree.frame!=tree.checked && tree.offset!=998 && tree.offset!=-498){
            const unsigned err=(unsigned)tree_abs(tree.offset);
            tree.checked=tree.frame;
            if(err>RC_VISUAL_CENTER_BAND_PERMILLE){
                if(tree.demo_return){tree_trim_begin(now);return;}
                if(tree.demo && !tree.scale){tree_abort(T_STATIONARY_OFFSET,now);return;}
                if(tree.offset>0 || (tree.before && err>tree.before+12u)){tree_abort(T_MISSED,now);return;}
                tree.before=(uint16_t)err;
                tree.goal=(uint16_t)(d+(err>130u?10u:err>65u?5u:3u));
                tree_phase_set(CREEP,now);return;
            }
            tree.frames=1;
        }
        // No second frame deadline while motionless. The 5 s station
        // deadline and any conflicting observation still invalidate the lock.
        if(tree.frames && depth && tree.ranges>=2){
            if(tree.preparing){
                tree.preparing=false;tree_phase_set(DEMO_BACK,now);return;
            }
            tree_phase_set(COATING,now);
            spray_tick(&spray,&spray_io,false,now);
        }
        return;
    }
    if(tree.phase==COATING && !tree_quiet()){tree_abort(T_WHEEL,now);return;}
    if(tree.phase==COATING && spray.state==SPRAY_ASCEND && servo_last_sent!=spray.closed){
        tree_abort(T_SPRAY,now);return;
    }
    /* A seated NC contact is expected through closure and initial lift.
     * Use the saved homing measurement plus one burst. */
    if(spray.state==SPRAY_ASCEND){
        if(spray.position>0 && !(flags&(RC_LIMIT_LOW_RAW|RC_LIMIT_LOW_STABLE|RC_LIMIT_DOWN_BLOCKED)))
            tree.released=true;
        int32_t budget=(int32_t)spray.release_pulses+128;
        if(budget<512)budget=512;
        if(budget>RC_LIMIT_RELEASE_PULSES)budget=RC_LIMIT_RELEASE_PULSES;
        if(!tree.released && spray.position>=budget){tree_abort(T_BASE,now);return;}
    }
    if(spray.state==SPRAY_OPEN_TOP && !tree.released){tree_abort(T_BASE,now);return;}
    if(tree.released && (flags&RC_LIMIT_LOW_RAW) &&
       (spray.state==SPRAY_ASCEND || spray.state==SPRAY_OPEN_TOP)){
        tree_abort(T_LOW_EARLY,now);return;
    }
    /* On descent let spray_tick count the interrupted burst BEFORE applying
     * its +/-128 pulse end-contact tolerance. Never issue an extra down step. */
    const bool returning=spray.state==SPRAY_RETURN;
    spray_tick(&spray,&spray_io,false,now);
    if(spray.state==SPRAY_FAULT){
        tree_abort(returning && spray.reason==SPRAY_STOP_LIMIT?T_LOW_EARLY:T_SPRAY,now);return;
    }
    if(tree.phase==COATING) {
        /* The opened claw crosses the side ToF beams. Remain parked
         * throughout descent and do not apply exit-clearance gates here.
         * Departure starts only after the physical lower contact is stable. */
        if(spray.state!=SPRAY_RETURN && spray.state!=SPRAY_DONE)return;
        if(!tree.released || spray.servo_pending || spray.servo!=spray.opened || servo_last_sent!=spray.opened || spray.pump){
            tree_abort(T_SPRAY,now);return;
        }
        if(spray.state!=SPRAY_DONE)return;
        if(!tree.done_at)tree.done_at=now;
        if(!bottom(flags)){
            if(now-tree.done_at>300u)tree_abort(T_RETURN_LOW,now);
            return;
        }
        for(unsigned j=0;j<4;j++)tree.travel[j]=0;
        tree.depart_at=now;
        tree_phase_set(tree.fixed_base?PARKING:DEPART,now);
        if(tree.fixed_base)tree.zero=now;
        tree.range_seq=probe[2].seq;return;
    }
    if(spray.pump || servo_last_sent!=spray.opened || spray.servo!=spray.opened || (spray.state!=SPRAY_RETURN && spray.state!=SPRAY_DONE)){
        tree_abort(T_SPRAY,now);return;
    }
    if(spray.state==SPRAY_DONE && !tree.done_at)tree.done_at=now;
    if(spray.state==SPRAY_DONE && !bottom(flags) && now-tree.done_at>300u){
        tree_abort(T_RETURN_LOW,now);return;
    }
    // A qualified rear echo has already commanded a stop. Neither an
    // empty background nor a lost echo can restart motion or halt return.
    if(tree.phase==PASSING || tree.phase==PARKING) {
        if(!tree.demo && d>185u){tree_abort(T_TAIL,now);return;}
        if(!tree_quiet()){
            if(elapsed>1800u){tree_abort(T_WHEEL,now);return;}
            tree.zero=now;
            return;
        }
        if(tree.phase==PASSING){tree.phase=PARKING;tree.zero=now;}
        if(spray.state==SPRAY_DONE && bottom(flags) && now-tree.zero>=400u){
            spray.work_percent=spray.stored.work_percent;tree_phase_set(COMPLETE,now);spray.state=SPRAY_OFF;
        }
        return;
    }
    if(tree.phase==DEPART && (!bottom(flags) || spray.state!=SPRAY_DONE)){tree_abort(T_RETURN_LOW,now);return;}
    if(tree.demo && tree.phase==DEPART){
        if(elapsed>=350u+tree.demo_ms[0]){
            tree_brake(now);tree_phase_set(PASSING,now);return;
        }
        if(elapsed<350u)return;
        tree_demo_drive(now,(int16_t)tree.demo_pwm[0]);
        return;
    }
    if(d>=155u || now-tree.depart_at>13000u){tree_abort(T_TAIL,now);return;}
    if(elapsed<350u)return;
    if(!empty_side(1)){tree_abort(T_RANGE,now);return;}
    if(tree.range_seq!=probe[2].seq){
        tree.range_seq=probe[2].seq;
        const int mm=probe[2].mm;
        const bool hit=!probe[2].status && mm>=175 && mm<=215;
        if(!hit && !empty_side(2)){tree_abort(T_RANGE,now);return;}
        if(hit){
            tree_brake(now);
            if(d<45u || d>130u){tree_abort(T_TAIL,now);return;}
            tree_phase_set(PASSING,now);return;
        }
    }
    if(elapsed<350u)return;
    tree_drive(now);
}
