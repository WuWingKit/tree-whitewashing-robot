#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Network-order address bytes. Accept only this AP's IPv4 destination,
 * including lwIP's IPv4-mapped IPv6 representation on dual-stack sockets. */
static inline bool rc_camera_ap_address(const uint8_t *address, size_t length) {
    static const uint8_t ap[4]={192,168,4,1};
    size_t offset=0;
    if (!address) return false;
    if (length==16) {
        for (size_t i=0;i<10;i++) if (address[i]) return false;
        if (address[10]!=255 || address[11]!=255) return false;
        offset=12;
    } else if (length!=4) return false;
    for (size_t i=0;i<4;i++) if (address[offset+i]!=ap[i]) return false;
    return true;
}
