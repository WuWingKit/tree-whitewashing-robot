/* V4.2 PID build only. One supervised, straight pass with a brown 25 mm
 * pipe already visible to the right camera. No route following or retry.
 * This header is also compiled against simulated IO by test_single_tree.c. */
#pragma once
enum tree_phase { IDLE, OPENING, OBSERVE, CREEP, VERIFY, COATING,
                  DEPART, PASSING, PARKING, COMPLETE, ABORTED };
enum tree_error { T_OK, T_PRECHECK, T_LINK, T_WHEEL, T_RANGE, T_CAMERA, T_MISSED,
                  T_DEPTH, T_SPRAY, T_TAIL, T_TIMEOUT, T_STOP, T_BASE };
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
    uint16_t seq, frame, checked, range_seq, scale, goal, before, tail_start;
    int16_t offset;
    int32_t travel[4];
    unsigned frames, ranges, hits, clear, last_hit;
    bool moving, released, have_frame, stopped, settled;
} tree;
/* Free rolling reference (mod 65536). Each unit = 1/4 mean encoder edge. */
static uint16_t roll_sum;
static bool tree_active(void) {return tree.phase>=OPENING && tree.phase<=PARKING;}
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
    else if(error==T_BASE)reason=SPRAY_STOP_LIMIT;
    else if(error==T_SPRAY)reason=SPRAY_STOP_SERVO;
    spray_stop(&spray,&spray_io,reason);
    tree.phase=ABORTED;tree.error=error;tree.moving=false;
}
static void tree_phase_set(enum tree_phase phase,uint32_t now) {
    tree.phase=phase;tree.since=now;tree.checked=tree.frame;
    tree.frames=tree.ranges=0;tree.range_seq=probe[0].seq;
    tree.settled=false;
}
static bool tree_quiet(void) {
    for(unsigned j=0;j<4;j++) if(wheel_cps[j])return false;
    return true;
}
static void tree_edges(uint32_t now,uint32_t elapsed,uint8_t overflow) {
    for(unsigned j=0;j<4;j++)roll_sum=(uint16_t)(roll_sum+wheel_last_edges(j));
    if(!tree_active())return;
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
    if((max_edge-min_edge)*100>tree.scale*12 || min_edge < -2 ||
       ((tree.phase==COATING || tree.phase==OPENING) && !tree_quiet()))
        tree_abort(T_WHEEL,now);
}
static void tree_read(unsigned id,int16_t mm,int16_t status,uint16_t seq,uint32_t now) {
    tree_range_t *p=&probe[id];
    if(!p->seen || p->seq!=seq)*p=(tree_range_t){seq,mm,status,now,true};
}
static bool tree_probes(uint32_t now) {
    for(unsigned j=0;j<3;j++){
        const tree_range_t *p=&probe[j];
        if(!p->seen || now-p->at>=500u || (p->status!=0 && p->status!=7) ||
           (!p->status && (p->mm<20 || p->mm>765)))return false;
    }
    return true;
}
static bool bottom(uint16_t limits){return (limits&63u)==(RC_LIMIT_LOW_RAW|RC_LIMIT_LOW_STABLE|RC_LIMIT_DOWN_BLOCKED);}
static bool empty_side(unsigned j) {return probe[j].status==7 || probe[j].mm>=250;}
static void tree_begin(const rc_frame_t *f,uint32_t now) {
    /* Bits 0..10 carry encoder ticks/100 mm. Bits 11..12 index the cycle speed.
       Index zero preserves the old 3600 Hz packet. */
    const uint16_t scale=(uint16_t)f->right&2047u;
    const int16_t hz=(int16_t)(3600+1200*((uint16_t)f->right>>11));
    spray.last_command=f->seq;spray.result=RC_SPRAY_REJECTED;
    tree.phase=ABORTED;tree.error=T_PRECHECK;
    if(spray.state!=SPRAY_CALIBRATE || now-spray.lease_at>=RC_SPRAY_MCU_TIMEOUT_MS ||
       !spray_saved(&spray) || spray.slide_delta || spray.servo_pending || spray.hold_mode ||
       spray.up_a || !bottom(spray_io.limits()) || !tree_quiet() || wheel_fault ||
       f->right<0 || f->right>8144 || scale<80 || scale>2000 || !tree_probes(now) || !empty_side(1) || !empty_side(2))return;
    spray.position=0;spray.low_set=true;
    if(!spray_ready(&spray))return;
    spray.last_command=(uint16_t)(f->seq-1u);
    const rc_frame_t run={RC_SPRAY,f->seq,f->left==RC_TREE_WET?RC_SPRAY_AUTO_WET:RC_SPRAY_AUTO_DRY,hz};
    spray_command(&spray,&spray_io,&run,servo_position,now);
    if(spray.state!=SPRAY_OPEN_FIRST)return;
    tree=(struct tree_session){.phase=OPENING,.scale=scale,.seq=f->seq,
             .start=now,.since=now,.link=now,.offset=999};
    spray.cycle_end+=30000u;
}
/* Only the paired ESP can refresh this lease. Repeating a UART packet or
 * reusing an image cannot advance the stationary verification counters. */
static void tree_receive(const rc_frame_t *f,uint32_t now) {
    if(f->type==RC_STOP){tree_abort(T_STOP,now);return;}
    if(f->type!=RC_TREE_FRAME || (int16_t)(f->seq-tree.seq)<=0)return;
    if(now-tree.link>=350u){tree_abort(T_LINK,now);return;}
    tree.link=now;tree.seq=f->seq;
    if(f->left==999){tree.offset=999;return;}
    if(f->left < -450 || f->left>450){tree.offset=999;return;}
    if(!tree.have_frame || (int16_t)((uint16_t)f->right-tree.frame)>0){
        tree.have_frame=true;tree.frame=(uint16_t)f->right;tree.offset=f->left;tree.frame_at=now;
    }
}
static void tree_brake(uint32_t now) {
    rc_control_stop(&control,now);tree.moving=false;tree.stopped=false;
}
static void tree_drive(uint32_t now) {
    if(!tree.moving) {
        const rc_frame_t arm={RC_ARM,tree.seq,0,0};
        if(!rc_control_command(&control,&arm,now)){tree_abort(T_WHEEL,now);return;}
        tree.moving=true;
    }
    /* Encoder A falling edges per 100 mm, 15 mm/s approach, 25 mm/s exit. */
    int request=(tree.phase==CREEP?15:25)*tree.scale*RC_MAX_DUTY/(100*ROBOT_WHEEL_FULL_SCALE_CPS);
    if(request<10)request=10;
    if(request>80)request=80;
    const rc_frame_t drive={RC_DRIVE,tree.seq,(int16_t)request,(int16_t)request};
    if(!rc_control_command(&control,&drive,now))tree_abort(T_WHEEL,now);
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
    if(!tree_probes(now)){tree_abort(T_RANGE,now);return;}
    if(tree.phase<=VERIFY && spray.state==SPRAY_GO_LOW &&
       (spray.servo!=spray.opened || servo_last_sent!=spray.opened || spray.pump)){
        tree_abort(T_SPRAY,now);return;
    }
    if(tree.phase<=VERIFY && (!bottom(flags) || !empty_side(1) || !empty_side(2) ||
       (!probe[0].status && probe[0].mm<114))){tree_abort(T_DEPTH,now);return;}
    if(tree.phase<=VERIFY && (now-tree.start>25000u || d>85u)){tree_abort(T_TIMEOUT,now);return;}
    if(tree.phase==OPENING) {
        if(spray.state==SPRAY_OPEN_FIRST)spray_tick(&spray,&spray_io,false,now);
        if(spray.state==SPRAY_GO_LOW && elapsed>=1000u)tree_phase_set(OBSERVE,now);
        return;
    }
    if(tree.phase<=VERIFY) {
        const bool seen=tree.have_frame && tree.offset!=999 && now-tree.frame_at<500u;
        const unsigned err=(unsigned)(tree.offset<0?-tree.offset:tree.offset);
        if(!seen){
            if(tree.moving || elapsed>2500u){tree_abort(T_CAMERA,now);return;}
            tree.frames=tree.ranges=0;return;
        }
        if(tree.phase==CREEP){
            if(tree.offset>30 || err>tree.before+18u){tree_abort(T_MISSED,now);return;}
            if(err<=30u || d>=tree.goal){
                tree_brake(now);tree_phase_set(OBSERVE,now);
            } else if(elapsed>1800u)tree_abort(T_WHEEL,now);
            else tree_drive(now);
            return;
        }
        if(!tree_quiet())tree.settled=false;
        else if(!tree.settled){tree.settled=true;tree.zero=now;}
        if(!tree.settled || now-tree.zero<500u){
            tree.frames=tree.ranges=0;
            if(elapsed>1600u){tree_abort(T_WHEEL,now);return;}
            tree.checked=tree.frame;tree.range_seq=probe[0].seq;return;
        }
        if(elapsed>4000u){tree_abort(T_DEPTH,now);return;}
        if(tree.frame!=tree.checked) {
            tree.checked=tree.frame;
            if(err>30u){
                /* Front of the vehicle is left in the upright right-camera view. */
                if(tree.offset>0 || (tree.before && err>tree.before+12u)){tree_abort(T_MISSED,now);return;}
                tree.before=(uint16_t)err;
                tree.goal=(uint16_t)(d+(err>130u?10u:err>65u?5u:3u));
                tree_phase_set(CREEP,now);return;
            }
            if(tree.phase==OBSERVE) {
                tree_phase_set(VERIFY,now);
                tree.settled=true; /* remained stationary through OBSERVE */
            }
            else tree.frames++;
        }
        if(tree.phase==VERIFY && probe[0].seq!=tree.range_seq){
            tree.range_seq=probe[0].seq;
            if(probe[0].status || probe[0].mm<114 || probe[0].mm>123)tree.ranges=0;
            else tree.ranges++;
        }
        if(tree.frames>=2 && tree.ranges>=3 && !probe[0].status && probe[0].mm<=123){
            tree_phase_set(COATING,now);
            spray_tick(&spray,&spray_io,false,now);
        }
        return;
    }
    if(tree.phase==COATING && !tree_quiet()){tree_abort(T_WHEEL,now);return;}
    if(tree.phase==COATING && (!empty_side(1)||!empty_side(2))){tree_abort(T_RANGE,now);return;}
    if(tree.phase==COATING && spray.state==SPRAY_ASCEND && servo_last_sent!=spray.closed){
        tree_abort(T_SPRAY,now);return;
    }
    if(tree.phase==COATING && spray.state==SPRAY_CLOSE &&
       (!bottom(flags) || probe[0].status || probe[0].mm<114 || probe[0].mm>123)){tree_abort(T_DEPTH,now);return;}
    if(!(flags&RC_LIMIT_LOW_RAW))tree.released=true;
    if((spray.position>512 && !tree.released) || (tree.released && (flags&RC_LIMIT_LOW_RAW) && spray.position>128)){tree_abort(T_BASE,now);return;}
    spray_tick(&spray,&spray_io,false,now);
    if(spray.state==SPRAY_FAULT){tree_abort(T_SPRAY,now);return;}
    if(tree.phase==COATING) {
        if(spray.state!=SPRAY_RETURN)return;
        if(!tree.released || spray.servo_pending || spray.servo!=spray.opened || servo_last_sent!=spray.opened || spray.pump){
            tree_abort(T_SPRAY,now);return;
        }
        for(unsigned j=0;j<4;j++)tree.travel[j]=0;
        tree.depart_at=now;tree_phase_set(DEPART,now);tree.range_seq=probe[2].seq;return;
    }
    if(spray.pump || servo_last_sent!=spray.opened || spray.servo!=spray.opened || (spray.state!=SPRAY_RETURN && spray.state!=SPRAY_DONE)){
        tree_abort(T_SPRAY,now);return;
    }
    if(spray.state==SPRAY_DONE && !tree.done_at)tree.done_at=now;
    if(spray.state==SPRAY_DONE && !bottom(flags) && now-tree.done_at>300u){
        tree_abort(T_BASE,now);return;
    }
    if(tree.phase==PARKING) {
        if(d>185u){tree_abort(T_TAIL,now);return;}
        if(!tree_quiet()){
            if(elapsed>1800u){tree_abort(T_WHEEL,now);return;}
            tree.stopped=false;return;
        }
        if(!tree.stopped){tree.stopped=true;tree.zero=now;}
        if(spray.state==SPRAY_DONE && bottom(flags) && now-tree.zero>=400u){
            tree_phase_set(COMPLETE,now);spray.state=SPRAY_OFF;
        }
        return;
    }
    if(d>=180u || now-tree.depart_at>13000u){tree_abort(T_TAIL,now);return;}
    if(!empty_side(1)){tree_abort(T_RANGE,now);return;}
    if(elapsed<350u && tree.phase==DEPART)return;
    if(tree.range_seq!=probe[2].seq){
        tree.range_seq=probe[2].seq;
        const int mm=probe[2].mm;
        const bool hit=!probe[2].status && mm>=175 && mm<=215;
        if(!hit && !empty_side(2)){tree_abort(T_RANGE,now);return;}
        if(tree.phase==DEPART){
            if(!hit)tree.hits=0;
            else {
                if(d<45u || d>130u){tree_abort(T_TAIL,now);return;}
                if(!tree.hits)tree.tail_start=(uint16_t)d;
                if(++tree.hits>=3 && d>=tree.tail_start+8u){
                    tree.last_hit=d;tree_phase_set(PASSING,now);
                }
            }
        } else if(hit){
            tree.last_hit=d;tree.clear=0;
        } else if(tree.last_hit<110u && d>=120u) {
            /* A short echo on the leading edge is not evidence of passage.
             * Require a hit at/after the nominal rear sensor axis. */
            tree_abort(T_TAIL,now);return;
        } else if(d>=135u && tree.last_hit>=110u && ++tree.clear>=3){
            tree_brake(now);tree_phase_set(PARKING,now);return;
        }
    }
    tree_drive(now);
}
