// Coordinator-owned API fixture. Do not edit expectations or replace this file.
#include "linux_port/native_audio_factory.h"
#include "ole2.h"
#include "dsound.h"
#include <cstdio>
namespace {
unsigned failures;
constexpr GUID unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
constexpr GUID zero{};
void check(bool value,const char* label) {
    failures += !value;
    std::printf("%s %s\n",value ? "OK" : "FAIL",label);
}
void identity(IUnknown* object) {
    IUnknown* first=nullptr;
    check(object->QueryInterface(unknown,reinterpret_cast<void**>(&first))==S_OK && first,
          "actual IID_IUnknown is accepted");
    void* rejected=reinterpret_cast<void*>(1);
    check(FAILED(object->QueryInterface(zero,&rejected)) && !rejected,
          "GUID_NULL is rejected with null output");
    check(FAILED(object->QueryInterface(unknown,nullptr)),"null QI output fails");
    if (first) {
        IUnknown* again=nullptr;
        check(first->QueryInterface(unknown,reinterpret_cast<void**>(&again))==S_OK && again==first,
              "IUnknown identity is stable");
        if (again) again->Release();
        first->Release();
    }
}
}
int main() {
    check(SUCCEEDED(CoInitialize(nullptr)),"initialize native COM");
    IDirectSound* device=nullptr;
    check(CoCreateInstance(CLSID_DirectSound,nullptr,CLSCTX_INPROC_SERVER,
          IID_IDirectSound,reinterpret_cast<void**>(&device))==S_OK && device,
          "actual DirectSound factory creates interface");
    if (!device) return 1;
    identity(device);
    DSBUFFERDESC description{};
    description.dwSize=sizeof(description);
    description.dwFlags=DSBCAPS_PRIMARYBUFFER|DSBCAPS_CTRL3D;
    IDirectSoundBuffer* primary=nullptr;
    check(device->CreateSoundBuffer(&description,&primary,nullptr)==DS_OK && primary,
          "primary descriptor needs neither format nor sample bytes");
    if (primary) {
        identity(primary);
        IDirectSound3DListener* listener=nullptr;
        check(primary->QueryInterface(IID_IDirectSound3DListener,
              reinterpret_cast<void**>(&listener))==S_OK && listener,
              "primary exposes the actual listener interface");
        if (listener) {
            IUnknown* a=nullptr;IUnknown* b=nullptr;
            check(primary->QueryInterface(unknown,reinterpret_cast<void**>(&a))==S_OK &&
                  listener->QueryInterface(unknown,reinterpret_cast<void**>(&b))==S_OK && a==b,
                  "listener and primary share canonical IUnknown");
            if (a) a->Release();
            if (b) b->Release();
            listener->Release();
        }
        primary->Release();
    }
    device->Release();
    CoUninitialize();
    return failures ? 1 : 0;
}
