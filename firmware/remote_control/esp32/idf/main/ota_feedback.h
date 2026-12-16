#pragma once
#include <stdint.h>
/* Read the clock after dequeue, never a main-loop timestamp captured earlier. */
template<class Clock>
static bool ota_offer_fresh(Clock clock,uint32_t received){
    return (uint32_t)(clock()-received)<1500u;
}
/* Reacquire a full fresh stop report after a blocking HTTPS/flash operation.
 * Every attempt sends STOP. Success still requires the original full gate. */
template<class Clock,class Stop,class Ready,class Pause>
static bool ota_refresh_stopped(Clock clock,Stop stop,Ready ready,Pause pause){
    const uint32_t began=clock();
    do{
        stop();
        if(ready())return true;
        pause();
    }while((uint32_t)(clock()-began)<350u);
    return false;
}
