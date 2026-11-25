#include "linux_port/native_audio_factory.h"
#include "linux_port/native_com.h"
#include "linux_port/win32_sync.h"
#include "linux_port/native_primitives.h"
#include "linux_port/audio_backend.h"
#include "ole2.h"
#include "dsound.h"
#include <cstdio>
#include <cstring>
static unsigned failures;
static void check(bool ok,const char* text) {
 std::printf("%s %s\n",ok?"OK":"FAIL",text);failures+=!ok;
}
int main(int argc,char** argv) {
 if (argc==2 && std::strcmp(argv[1],"mono")==0) {
  fl_port::NullAudioBackend backend;
  fl_port::AudioConfig config{};config.channels=1;config.sample_rate=32000;config.buffer_frames=16;
  check(backend.init(config),"accept mono sink configuration");
  backend.update(); // Output buffer must match mixer channel count, even in silence.
  backend.shutdown();return failures?1:0;
 }
 CoInitialize(nullptr);
 fl_port::NullAudioBackend backend;fl_port::AudioConfig cfg{};cfg.buffer_frames=2;
 check(backend.init(cfg),"initialize deterministic real mixer");
 fl_port::set_default_audio_backend(&backend);
 IDirectSound* sound=nullptr;
 auto hr=CoCreateInstance(CLSID_DirectSound,nullptr,CLSCTX_INPROC_SERVER,IID_IDirectSound,reinterpret_cast<void**>(&sound));
 check(hr>=0 && sound,"actual DirectSound factory");if(!sound)return 2;
 check(sound->Initialize(nullptr)>=0,"initialize real sound facade");
 WAVEFORMATEX wave{};wave.wFormatTag=WAVE_FORMAT_PCM;wave.nChannels=2;
 wave.nSamplesPerSec=44100;wave.wBitsPerSample=16;wave.nBlockAlign=4;wave.nAvgBytesPerSec=176400;
 DSBUFFERDESC desc{};desc.dwSize=sizeof(desc);desc.dwFlags=DSBCAPS_CTRLPOSITIONNOTIFY;
 desc.dwBufferBytes=16;desc.lpwfxFormat=&wave;
 IDirectSoundBuffer* buffer=nullptr;check(sound->CreateSoundBuffer(&desc,&buffer,nullptr)>=0 && buffer,"create actual ring buffer");if(!buffer)return 2;
 if(argc==2 && std::strcmp(argv[1],"seek")==0) {
  check(buffer->Play(0,0,DSBPLAY_LOOPING)>=0,"play buffer without notifications");
  check(buffer->SetCurrentPosition(8)>=0,"seek does not require notification registration");
  buffer->Stop();buffer->Release();sound->Release();
  fl_port::set_default_audio_backend(nullptr);backend.shutdown();CoUninitialize();return failures?1:0;
 }
 IDirectSoundNotify* notify=nullptr;check(buffer->QueryInterface(IID_IDirectSoundNotify,reinterpret_cast<void**>(&notify))>=0 && notify,"real notify interface");if(!notify)return 2;
 HANDLE marker=fl_sync_event(0,0,nullptr),stop=fl_sync_event(0,0,nullptr);
 DSBPOSITIONNOTIFY positions[]={{8,marker},{DSBPN_OFFSETSTOP,stop}};
 check(notify->SetNotificationPositions(2,positions)>=0,"accept documented terminal stop marker");
 check(buffer->Play(0,0,0)>=0,"start nonlooping playback");
 backend.update();
 check(fl_sync_wait(1,&marker,FALSE,0)==WAIT_OBJECT_0,"signal consumed marker without cursor polling");
 check(fl_sync_wait(1,&stop,FALSE,0)==WAIT_TIMEOUT,"stop event remains clear during playback");
 backend.update();
 check(fl_sync_wait(1,&stop,FALSE,0)==WAIT_OBJECT_0,"signal natural nonlooping completion");
 check(buffer->SetCurrentPosition(0)>=0,"seek completed buffer for replay");
 check(buffer->Play(0,0,DSBPLAY_LOOPING)>=0,"restart looping playback");
 check(buffer->Stop()>=0,"explicit stop succeeds");
 check(fl_sync_wait(1,&stop,FALSE,0)==WAIT_OBJECT_0,"explicit Stop signals stop marker");
 notify->Release();buffer->Release();sound->Release();fl_sync_close(marker);fl_sync_close(stop);
 fl_port::set_default_audio_backend(nullptr);backend.shutdown();CoUninitialize();return failures?1:0;
}
