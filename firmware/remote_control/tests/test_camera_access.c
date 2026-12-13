#include <assert.h>
#include <stdio.h>
#include "rc_camera_access.h"
int main(void) {
    uint8_t ap[4]={192,168,4,1},station[4]={192,168,43,2};
    uint8_t mapped[16]={0,0,0,0,0,0,0,0,0,0,255,255,192,168,4,1};
    assert(rc_camera_ap_address(ap,4));
    assert(rc_camera_ap_address(mapped,16));
    assert(!rc_camera_ap_address(station,4));
    mapped[15]=2;assert(!rc_camera_ap_address(mapped,16));
    mapped[15]=1;mapped[10]=0;assert(!rc_camera_ap_address(mapped,16));
    mapped[10]=255;mapped[0]=32;assert(!rc_camera_ap_address(mapped,16));
    assert(!rc_camera_ap_address(ap,0));assert(!rc_camera_ap_address(ap,3));
    assert(!rc_camera_ap_address(mapped,15));assert(!rc_camera_ap_address(NULL,4));
    puts("PASS camera AP access: IPv4 and mapped IPv6 allowed; station, native IPv6 and malformed addresses denied");
    return 0;
}
