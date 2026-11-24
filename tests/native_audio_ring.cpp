#include "linux_port/audio_ring_source.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

static unsigned failures;
static void check(bool ok,const char* reason) {
    std::printf("%s %s\n",ok?"OK":"FAIL",reason);failures+=!ok;
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    fl_port::AudioRingSource ring;
    if(std::strcmp(argv[1],"decode")==0) {
        const std::array<std::int32_t,2> pcm{536870912,-1073741824};
        check(ring.set_format(sizeof(pcm),1,4,1,32),"PCM32 format");
        check(ring.write_bytes_at(0,reinterpret_cast<const unsigned char*>(pcm.data()),sizeof(pcm)),"PCM32 upload");
        float sample=0;check(ring.read_frame(0,&sample)&&sample==.25f,"PCM32 positive integer scaling");
        check(ring.read_frame(1,&sample)&&sample==-.5f,"PCM32 negative integer scaling");
        const std::array<float,2> ieee{.25f,-.5f};
        check(ring.set_format(sizeof(ieee),1,4,3,32),"IEEE float32 format");
        check(ring.write_bytes_at(0,reinterpret_cast<const unsigned char*>(ieee.data()),sizeof(ieee)),"IEEE float upload");
        check(ring.read_frame(0,&sample)&&sample==.25f,"IEEE positive float bit interpretation");
        check(ring.read_frame(1,&sample)&&sample==-.5f,"IEEE negative float bit interpretation");
    } else if(std::strcmp(argv[1],"alignment")==0) {
        check(!ring.set_format(8,1,1,1,16),"reject PCM stride smaller than one sample");
        check(!ring.set_format(8,2,2,1,16),"reject stereo stride smaller than one frame");
        check(!ring.set_format(8,1,8,1,16),"reject padded non-PCM frame declaration");
        check(!ring.set_format(7,1,2,1,16),"reject truncated final PCM frame");
        check(!ring.set_format(8,1,2,3,16),"IEEE float format requires32 bits");
        check(!ring.set_format(8,1,2,0x55,16),"reject compressed tag as decoded PCM");
    } else if(std::strcmp(argv[1],"oversize")==0) {
        const std::array<unsigned char,8> data{};
        check(ring.set_format(4,1,2,1,16),"small ring format");
        check(!ring.write_bytes_at(3,data.data(),data.size()),"oversized wrapping write fails without corruption");
    } else return 2;
    return failures?1:0;
}
