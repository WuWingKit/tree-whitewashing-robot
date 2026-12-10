#include "brown_detection.h"
#include "camera_image.h"
#include "jpge.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

class Memory : public jpge::output_stream {
public:
    std::vector<unsigned char> bytes;
    size_t capacity=60*1024;
    bool put_buf(const void *p,int n) override {
        if(n<0||(size_t)n>capacity-bytes.size())return false;
        const auto *b=static_cast<const unsigned char*>(p);bytes.insert(bytes.end(),b,b+n);return true;
    }
    jpge::uint get_size() const override{return (jpge::uint)bytes.size();}
};
static bool encode(const std::vector<unsigned char>&rgb,Memory &stream) {
    jpge::jpeg_encoder encoder;jpge::params parameters;
    parameters.m_quality=CAMERA_IMAGE_JPEG_QUALITY;parameters.m_subsampling=jpge::H1V1;
    bool ok=encoder.init(&stream,160,120,3,parameters);
    for(unsigned y=0;ok && y<120;y++)ok=encoder.process_scanline(rgb.data()+3*y*160);
    if(ok)ok=encoder.process_scanline(nullptr);
    encoder.deinit();return ok;
}
int main(int argc,char **argv) {
    assert(argc==2||argc==3);
    constexpr unsigned n=160*120;
    std::vector<unsigned char> rgb(3*n,25),mask(n),temporary(n);
    std::vector<uint32_t> queue(n);
    for(unsigned y=10;y<110;y++)for(unsigned x=45;x<75;x++) {
        unsigned offset=3*(y*160+x);rgb[offset]=185;rgb[offset+1]=204;rgb[offset+2]=213;
    }
    Memory tiny;tiny.capacity=32;assert(!encode(rgb,tiny));
    brown_result_t result{};
    assert(brown_detect(rgb.data(),160,120,true,mask.data(),temporary.data(),queue.data(),n,&result));
    assert(result.count==1 && result.boxes[0].x==45 && result.boxes[0].w==30);
    camera_image_stats_t image_stats{};
    assert(camera_image_prepare(rgb.data(),160,120,reinterpret_cast<uint8_t*>(queue.data()),4*n,&image_stats));
    brown_draw(rgb.data(),160,120,&result,mask.data());
    Memory stream;assert(encode(rgb,stream));
    assert(stream.bytes.size()>4 && stream.bytes[0]==255 && stream.bytes[1]==216);
    const std::string path=std::string(argv[1])+"/brown-encoded.jpg";
    FILE *f=std::fopen(path.c_str(),"wb");assert(f);
    assert(std::fwrite(stream.bytes.data(),1,stream.bytes.size(),f)==stream.bytes.size());std::fclose(f);
    if(argc==3) {
        FILE *input=std::fopen(argv[2],"rb");assert(input);
        assert(std::fread(rgb.data(),1,rgb.size(),input)==rgb.size());std::fclose(input);
        assert(brown_detect(rgb.data(),160,120,true,mask.data(),temporary.data(),queue.data(),n,&result));
        assert(result.count==1);
        assert(camera_image_prepare(rgb.data(),160,120,reinterpret_cast<uint8_t*>(queue.data()),4*n,&image_stats));
        brown_draw(rgb.data(),160,120,&result,mask.data());Memory sample;assert(encode(rgb,sample));
        const std::string sample_path=std::string(argv[1])+"/camera-reference-encoded.jpg";
        FILE *sample_file=std::fopen(sample_path.c_str(),"wb");assert(sample_file);
        assert(std::fwrite(sample.bytes.data(),1,sample.bytes.size(),sample_file)==sample.bytes.size());std::fclose(sample_file);
        FILE *meta=std::fopen((std::string(argv[1])+"/camera-reference-result.json").c_str(),"w");assert(meta);
        std::fprintf(meta,"{\"candidates\":%u,\"bbox\":[%u,%u,%u,%u],\"reliable\":%s,\"incomplete\":%u}",result.count,result.boxes[0].x,result.boxes[0].y,result.boxes[0].w,result.boxes[0].h,result.boxes[0].reliable?"true":"false",result.boxes[0].incomplete);
        std::fclose(meta);
    }
    std::puts("PASS actual JPEG encoder: bounded stream, brown box drawing and valid JPEG output");
}
