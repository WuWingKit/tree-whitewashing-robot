#include "camera_link.h"
#include "../esp32/idf/main/stream_recovery.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t wire[CAMERA_LINK_PACKET], piece[CAMERA_LINK_PAYLOAD];
    camera_packet_t decoded;
    camera_packet_t packet = {CAMERA_LINK_FRAME, CAMERA_LINK_LAST, 0x1234, 60000,
                              sizeof piece, piece};
    size_t i;
    stream_recovery_t s = {0};
    assert(!stream_retry(&s, 6500, false));
    assert(!stream_retry(&s, 10999, true));
    assert(stream_retry(&s, 11000, true));
    assert(!stream_retry(&s, 18999, true));
    assert(stream_retry(&s, 19000, true));
    assert(!stream_retry(&s, 90000, true));
    stream_frame(&s, 90001);
    assert(!stream_retry(&s, 99000, true));
    stream_frame(&s, 99010);
    stream_frame(&s, 99030);
    stream_frame(&s, 99050);
    assert(s.attempts == 0);
    for (i=1; i<100; ++i) {
        stream_frame(&s, 99050 + i*250);
        assert(!stream_retry(&s, 99080 + i*250, true));
    }
    for (i = 0; i < sizeof piece; ++i) piece[i] = (uint8_t)i;
    camera_link_encode(wire, &packet);
    assert(camera_link_decode(wire, &decoded));
    assert(decoded.type == packet.type && decoded.flags == packet.flags);
    assert(decoded.frame == packet.frame && decoded.offset == packet.offset);
    assert(decoded.length == sizeof piece && !memcmp(decoded.data, piece, sizeof piece));
    for (i = 0; i < sizeof wire; ++i) {
        wire[i] ^= 1;
        assert(!camera_link_decode(wire, &decoded));
        wire[i] ^= 1;
    }
    packet.type = CAMERA_LINK_COMMAND;
    packet.length = 0;
    packet.data = NULL;
    camera_link_encode(wire, &packet);
    assert(camera_link_decode(wire, &decoded) && decoded.type == CAMERA_LINK_COMMAND && !decoded.length);
    /* Device identities survive the extended status without changing the
       fixed wire packet or losing the original 8-byte camera mode prefix. */
    memset(piece,0,sizeof piece);
    piece[8]=4;piece[9]=3;piece[10]=2;piece[11]=1;
    camera_write_u16(piece+12,0x214b);camera_write_u16(piece+14,0x7260);piece[16]=9;
    camera_write_u16(piece+18,0x0c45);camera_write_u16(piece+20,0x6367);
    packet.type=CAMERA_LINK_STATUS;packet.length=CAMERA_LINK_STATUS_DIAG_SIZE;packet.data=piece;
    camera_link_encode(wire,&packet);
    assert(camera_link_decode(wire,&decoded) && decoded.length==24);
    assert(decoded.data[11]==1 && decoded.data[16]==9 && camera_read_u16(decoded.data+12)==0x214b);
    assert(camera_read_u16(decoded.data+18)==0x0c45 && camera_read_u16(decoded.data+20)==0x6367);
    packet.length = CAMERA_LINK_PAYLOAD + 1;
    packet.data = piece;
    camera_link_encode(wire, &packet);
    assert(!camera_link_decode(wire, &decoded));
    camera_write_u32(wire, 0x12345678u);
    assert(wire[0] == 0x78 && wire[3] == 0x12 && camera_read_u32(wire) == 0x12345678u);
    piece[0] = 0xff; piece[1] = 0xd8; piece[2] = 0xff; piece[3] = 0xd9;
    assert(camera_is_jpeg(piece, 4) && !camera_is_jpeg(piece, 3) && !camera_is_jpeg(piece, 5));
    puts("Camera link: round trip, length bounds, byte order, CRC corruption and JPEG markers passed.");
    return 0;
}
