#include "linux_port/sdl_audio_backend.h"
#include <SDL3/SDL.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>

static void require(bool condition, const char* reason)
{
    if (!condition) { std::fprintf(stderr,"SDL audio contract: %s (%s)\n",reason,SDL_GetError()); std::abort(); }
}
int main(int argc,char** argv)
{
    require(argc==3,"mode and capture file");
    const bool mono=std::strcmp(argv[1],"mono")==0;
    fl_port::SdlAudioBackend backend;
    fl_port::AudioConfig config{};config.channels=mono?1:2;config.sample_rate=44100;config.buffer_frames=64;
    require(SDL_InitSubSystem(SDL_INIT_AUDIO), "borrow an existing application audio reference");
    auto invalid=config;invalid.channels=3;
    require(!backend.init(invalid) && !backend.is_initialized(),"reject unsupported channel configuration");
    invalid=config;invalid.device_name="no-such-audio-device-835ca1";
    require(!backend.init(invalid) && !backend.is_initialized(),"device error must not become silent success");
    require(backend.init(config) && backend.is_initialized(),"open actual SDL device stream");
    std::array<float,128> source{};
    for(unsigned i=0;i<64;++i) {
        source[i*config.channels]=.25f;
        if(!mono)source[i*2+1]=-.25f;
    }
    int voice=backend.play_pcm(source.data(),64,config.channels,1,0,true,44100);
    require(voice>0,"submit actual PCM voice");
    // No update() or main event pump: SDL must advance the production mixer itself.
    SDL_Delay(120);
    require(backend.is_playing(voice) && backend.is_initialized(),"callback owns autonomous playback clock");
    backend.stop_sound(voice);
    auto ring=std::make_shared<fl_port::AudioRingSource>();
    const unsigned alignment=unsigned(config.channels)*2;
    std::vector<std::int16_t> pcm(8*config.channels);
    for(unsigned i=0;i<pcm.size();++i)pcm[i]=(!mono && i%2)?-8192:8192;
    require(ring->set_format(pcm.size()*2,config.channels,alignment,1,16) &&
            ring->write_bytes_at(0,reinterpret_cast<const unsigned char*>(pcm.data()),pcm.size()*2),
            "upload actual streaming ring source");
    auto offset=fl_sync_event(0,0,nullptr),stop=fl_sync_event(0,0,nullptr);
    require(offset && stop,"actual main WinPR notification events");
    auto group=std::make_shared<fl_port::AudioNotifyGroup>(pcm.size()*2);
    group->attach(alignment*2,std::make_shared<fl_port::AudioNotifyHandle>(offset));
    group->attach_stop(std::make_shared<fl_port::AudioNotifyHandle>(stop));
    int streaming=backend.play_pcm_ring(ring,0,alignment,1,0,true,44100);
    require(streaming>0 && backend.attach_playback_notifications(streaming,group),"attach actual ring notifications");
    require(fl_sync_wait(1,&offset,0,2000)==0,"SDL callback wakes real ring offset event without polling update");
    backend.shutdown();
    std::size_t cursor=0,consumed=0;bool playing=true;
    require(!backend.query_ring_byte_cursor(streaming,&cursor,&consumed,&playing),
            "shutdown removes streaming voices after callback barrier");
    group.reset();ring.reset();fl_sync_close(offset);fl_sync_close(stop);
    require(SDL_WasInit(SDL_INIT_AUDIO)==SDL_INIT_AUDIO,"shutdown preserves borrowed application audio reference");
    require(!backend.is_initialized() && !backend.is_playing(voice),"ordinary shutdown stops voice and joins callbacks");
    backend.shutdown(); // idempotence, including no SDL/audio reference left
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDL_Quit();
    std::ifstream file(argv[2],std::ios::binary);
    std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(file),{}};
    require(bytes.size()>=512 && bytes.size()%4==0,"real SDL disk driver produced float PCM");
    unsigned positive=0,negative=0;bool bad=false;
    for(std::size_t i=0;i<bytes.size();i+=4) {
        float value;std::memcpy(&value,bytes.data()+i,4);
        if(!std::isfinite(value) || (value!=0 && value!=.25f && value!=-.25f))bad=true;
        positive+=value==.25f;negative+=value==-.25f;
    }
    if(!mono) for(std::size_t i=0;i+8<=bytes.size();i+=8) {
        float left,right;std::memcpy(&left,bytes.data()+i,4);std::memcpy(&right,bytes.data()+i+4,4);
        require((left==0 && right==0) || (left==.25f && right==-.25f),"exact stereo frame ordering");
    }
    std::fprintf(stderr,"capture=%zu positive=%u negative=%u\n",bytes.size(),positive,negative);
    require(!bad && positive>=128,"exact PCM amplitude through real SDL output");
    require(mono ? negative==0 : negative==positive,"mono/stereo channel samples and polarity");
    std::puts("SDL callback device PCM/shape/failure/ordinary teardown contracts passed");
}
