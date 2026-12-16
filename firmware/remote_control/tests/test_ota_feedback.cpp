#include <assert.h>
#include <stdio.h>
#include "../esp32/idf/main/ota_feedback.h"
int main(){
    uint32_t clock=120;
    assert(ota_offer_fresh([&](){return clock;},110));
    clock=1500;assert(!ota_offer_fresh([&](){return clock;},0));
    clock=1499;assert(ota_offer_fresh([&](){return clock;},0));
    clock=15;assert(ota_offer_fresh([&](){return clock;},0xfffffff0u));
    unsigned stops=0,reads=0;clock=0;
    const bool recovered=ota_refresh_stopped([&](){return clock;},[&](){++stops;},
        [&](){return ++reads>=3;},[&](){clock+=2;});
    assert(recovered && reads==3 && stops==3 && clock==4);
    clock=0;stops=reads=0;
    const bool absent=ota_refresh_stopped([&](){return clock;},[&](){++stops;},
        [&](){++reads;return false;},[&](){clock+=2;});
    assert(!absent && clock==350 && stops==175 && reads==175);
    clock=0xfffffff0u;stops=0;
    const bool wrapped=ota_refresh_stopped([&](){return clock;},[&](){++stops;},
        [](){return false;},[&](){clock+=2;});
    assert(!wrapped && stops==175 && clock==334);
    clock=0;bool fresh=false,armed=true,pump=true;
    const bool gated=ota_refresh_stopped([&](){return clock;},[](){},[&](){
        fresh=clock>=4;armed=clock<8;pump=clock<12;
        return fresh && !armed && !pump;
    },[&](){clock+=2;});
    assert(gated && clock==12 && fresh && !armed && !pump);
    puts("OTA feedback: dequeue clock, delayed reports, bounded stop, wrap and full gate passed");
}
