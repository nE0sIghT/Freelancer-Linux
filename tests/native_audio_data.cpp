#include "linux_port/native_audio_factory.h"
#include "linux_port/audio_backend.h"
#include "linux_port/alsa_audio_backend.h"
#include "dsound.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

static unsigned failures;
static void check(bool ok, const char* reason)
{
    std::printf("%s %s\n", ok ? "OK" : "FAIL", reason); failures += !ok;
}
static WAVEFORMATEX wave()
{
    WAVEFORMATEX value{};
    value.wFormatTag=WAVE_FORMAT_PCM; value.nChannels=2; value.nSamplesPerSec=44100;
    value.wBitsPerSample=16; value.nBlockAlign=4; value.nAvgBytesPerSec=176400;
    return value;
}
static bool transfer(IDirectSoundBuffer* buffer, const void* input, void* output)
{
    void* first=nullptr; void* second=nullptr; DWORD n1=0,n2=0;
    if(buffer->Lock(0,16,&first,&n1,&second,&n2,DSBLOCK_ENTIREBUFFER)<0 || !first || n1+n2!=16) return false;
    if(input) { std::memcpy(first,input,n1); if(n2) std::memcpy(second,static_cast<const char*>(input)+n1,n2); }
    if(output) { std::memcpy(output,first,n1); if(n2) std::memcpy(static_cast<char*>(output)+n1,second,n2); }
    return buffer->Unlock(first,n1,second,n2)>=0;
}
int main(int argc,char** argv)
{
    if(argc<2)return 2;
    const bool duplicate=std::strcmp(argv[1],"duplicate")==0;
    fl_port::NullAudioBackend nullBackend;
    fl_port::AlsaAudioBackend alsa;
    fl_port::AudioConfig cfg{};cfg.channels=2;cfg.sample_rate=44100;cfg.buffer_frames=4;
    cfg.device_name="capture";
    auto* backend=duplicate ? static_cast<fl_port::AudioBackend*>(&nullBackend) : static_cast<fl_port::AudioBackend*>(&alsa);
    check(backend->init(cfg),"initialize actual production mixer/provider");
    if(failures)return 1;
    fl_port::set_default_audio_backend(backend);
    check(fl_port::init_directsound_factory()>=0,"register actual DirectSound provider in main COM registry");
    IDirectSound* sound=nullptr;
    check(CoCreateInstance(CLSID_DirectSound,nullptr,1,IID_IDirectSound,reinterpret_cast<void**>(&sound))>=0 && sound,
          "actual main COM activation");
    if(!sound)return 1;
    check(sound->Initialize(nullptr)>=0,"initialize actual DirectSound");
    auto format=wave(); DSBUFFERDESC desc{};desc.dwSize=sizeof(desc);desc.dwBufferBytes=16;
    desc.dwFlags=DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPAN|DSBCAPS_CTRLFREQUENCY;desc.lpwfxFormat=&format;
    IDirectSoundBuffer* original=nullptr;
    check(sound->CreateSoundBuffer(&desc,&original,nullptr)>=0 && original,"create real secondary buffer");
    if(!original)return 1;
    const std::array<std::int16_t,8> pcm{8192,-8192,8192,-8192,8192,-8192,8192,-8192};
    check(transfer(original,pcm.data(),nullptr),"upload PCM before playback, as SoundManager does");
    if(duplicate) {
        check(original->SetVolume(-1200)>=0 && original->SetPan(400)>=0 && original->SetFrequency(32000)>=0,
              "configure original per-voice parameters");
        IDirectSoundBuffer* copy=nullptr;
        check(sound->DuplicateSoundBuffer(original,&copy)>=0 && copy && copy!=original,"duplicate actual SoundManager archetype buffer");
        if(copy) {
            LONG value=0; DWORD frequency=0;
            check(copy->GetVolume(&value)>=0 && value==-1200,"duplicate inherits volume");
            check(copy->GetPan(&value)>=0 && value==400,"duplicate inherits pan");
            check(copy->GetFrequency(&frequency)>=0 && frequency==32000,"duplicate inherits frequency");
            check(copy->SetVolume(-2400)>=0 && original->GetVolume(&value)>=0 && value==-1200,"duplicate volume is independent");
            check(copy->SetFrequency(48000)>=0 && original->GetFrequency(&frequency)>=0 && frequency==32000,
                  "duplicate frequency is independent");
            std::array<std::int16_t,8> read{};auto changed=pcm;changed.fill(4096);
            check(transfer(original,changed.data(),nullptr) && transfer(copy,nullptr,read.data()) && read==changed,
                  "original writes are visible through duplicate shared memory");
            changed.fill(-4096);
            check(transfer(copy,changed.data(),nullptr) && transfer(original,nullptr,read.data()) && read==changed,
                  "duplicate writes are visible through original shared memory");
            check(original->Play(0,0,DSBPLAY_LOOPING)>=0 && copy->Play(0,0,DSBPLAY_LOOPING)>=0 && copy->Stop()>=0,
                  "independent duplicate playback controls");
            DWORD status=0;check(original->GetStatus(&status)>=0 && (status&DSBSTATUS_PLAYING),"stopping duplicate leaves original playing");
            original->Stop();original->Release();original=nullptr;
            check(transfer(copy,nullptr,read.data()) && read==changed,"sample memory survives original release and Play/Stop");
            copy->Release();
        }
    } else {
        if(argc!=3)return 2;
        check(original->Play(0,0,DSBPLAY_LOOPING)>=0,"play already-uploaded PCM");backend->update();original->Stop();
        backend->shutdown();
        std::ifstream file(argv[2],std::ios::binary);
        const std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(file),{}};
        check(bytes.size()==32,"exact one-period stereo float capture");
        const std::array<float,2> expected{0.25f,-0.25f};
        if(bytes.size()==32)for(unsigned frame=0;frame<4;++frame)
            check(std::memcmp(bytes.data()+frame*8,expected.data(),8)==0,"Play preserves preloaded PCM through actual ALSA output");
    }
    if(original)original->Release();sound->Release();fl_port::shutdown_directsound_factory();
    fl_port::set_default_audio_backend(nullptr);backend->shutdown();
    return failures ? 1 : 0;
}
