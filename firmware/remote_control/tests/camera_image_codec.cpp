/* Host-only bridge: exercises the same JPGE source/settings as the firmware. */
#include "jpge.h"
#include <cstddef>
#include <cstring>
class BoundedImageStream : public jpge::output_stream {
public:
    unsigned char *data;
    size_t capacity,length=0;
    BoundedImageStream(unsigned char *p,size_t n):data(p),capacity(n){}
    bool put_buf(const void *p,int n) override {
        if(n<0 || (size_t)n>capacity-length)return false;
        if(n)std::memcpy(data+length,p,(size_t)n);
        length+=(size_t)n;return true;
    }
    jpge::uint get_size() const override {return (jpge::uint)length;}
};
extern "C" size_t camera_test_encode(const unsigned char *rgb,unsigned w,unsigned h,
                                    int quality,unsigned char *out,size_t capacity) {
    if(!rgb || !out || !w || !h || w>640 || h>480)return 0;
    BoundedImageStream stream(out,capacity);
    jpge::jpeg_encoder encoder;jpge::params parameters;
    parameters.m_quality=quality;parameters.m_subsampling=jpge::H1V1;
    bool ok=encoder.init(&stream,(int)w,(int)h,3,parameters);
    for(unsigned y=0;ok && y<h;y++)ok=encoder.process_scanline(rgb+3u*y*w);
    if(ok)ok=encoder.process_scanline(nullptr);
    encoder.deinit();return ok?stream.length:0;
}
