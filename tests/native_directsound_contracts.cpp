#include "linux_port/native_audio_factory.h"
#include "dsound.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
static unsigned failures;
static void check(bool ok,const char* why){std::printf("%s %s\n",ok?"OK":"FAIL",why);failures+=!ok;}
static IDirectSound* create(){
 IDirectSound* p=nullptr;
 check(CoCreateInstance(CLSID_DirectSound,nullptr,1,IID_IDirectSound,reinterpret_cast<void**>(&p))>=0&&p,"actual main COM activation");
 return p;
}
int main(int argc,char**argv){
 if(argc!=2)return 2;
 const bool lifecycle=std::strcmp(argv[1],"factory")==0;
 if(lifecycle){
  IDirectSound* premature=nullptr;
  auto hr=CoCreateInstance(CLSID_DirectSound,nullptr,1,IID_IDirectSound,reinterpret_cast<void**>(&premature));
  check(hr<0&&!premature,"factory is absent before explicit runtime initialization");
  if(premature)premature->Release();
 }
 check(fl_port::init_directsound_factory()>=0,"explicit factory initialization");
 auto* device=create();if(!device)return 1;
 check(device->Initialize(nullptr)>=0,"initialize DirectSound device");
 if(!lifecycle){
  WAVEFORMATEX base{};base.wFormatTag=WAVE_FORMAT_PCM;base.nChannels=2;
  base.nSamplesPerSec=44100;base.nBlockAlign=4;base.nAvgBytesPerSec=176400;base.wBitsPerSample=16;
  for(unsigned i=0;i<7;++i){
   auto fmt=base;DWORD bytes=16;
   if(i==0)fmt.nBlockAlign=1;
   if(i==1)fmt.wFormatTag=0x55;
   if(i==2)fmt.wFormatTag=3;
   if(i==3)fmt.nChannels=3;
   if(i==4)bytes=15;
   if(i==5)fmt.nAvgBytesPerSec=1;
   DSBUFFERDESC desc{};desc.dwSize=sizeof(desc);desc.dwBufferBytes=bytes;desc.lpwfxFormat=&fmt;
   if(i==6)desc.dwSize=1;
   IDirectSoundBuffer* buffer=nullptr;
   auto hr=device->CreateSoundBuffer(&desc,&buffer,nullptr);
   check(hr<0&&!buffer,"unsupported format/stride/descriptor returns failure without an object");
   if(buffer)buffer->Release();
  }
  DSBUFFERDESC desc{};desc.dwSize=sizeof(desc);desc.dwBufferBytes=16;desc.lpwfxFormat=&base;
  IDirectSoundBuffer* good=nullptr;
  check(device->CreateSoundBuffer(&desc,&good,nullptr)>=0&&good,"valid secondary PCM buffer still succeeds");
  if(good)good->Release();
 }
 fl_port::shutdown_directsound_factory();
 IDirectSound* removed=nullptr;
 check(CoCreateInstance(CLSID_DirectSound,nullptr,1,IID_IDirectSound,reinterpret_cast<void**>(&removed))<0&&!removed,
       "explicit shutdown removes factory from actual main registry");
 if(removed)removed->Release();
 DSCAPS caps{};caps.dwSize=sizeof(caps);
 check(device->GetCaps(&caps)>=0,"owned object remains valid until its ordinary Release");
 device->Release();fl_port::shutdown_directsound_factory();
 return failures?1:0;
}
