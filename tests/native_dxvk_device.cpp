// Real native i686 D3D8 device boundary: SDL window, Vulkan frame and Reset.
// Pass the source-built DXVK D3D8 library path; no retail game data is needed.
#include <windows.h>
#include "render/d3d8_min.h"
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <cstdio>
#include <type_traits>

static unsigned checks,failures;
static void check(bool value,const char* name) {
    ++checks;failures+=!value;std::printf("%s %s\n",value ? "OK" : "FAIL",name);
}
static LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM w,LPARAM l) {
    return DefWindowProcA(window,message,w,l);
}
int main(int argc,char** argv) {
    static_assert(sizeof(void*)==4,"real i686 fixture");
    static_assert(std::is_same<decltype(&Direct3DCreate8),FnDirect3DCreate8>::value,"native factory ABI");
    if (argc!=2) return 2;
    auto* library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if (!library) { std::fprintf(stderr,"%s\n",dlerror());return 2; }
    auto create=reinterpret_cast<FnDirect3DCreate8>(dlsym(library,"Direct3DCreate8"));
    check(create!=nullptr,"resolve native factory with UINT argument");
    auto* factory=create ? create(0x78) : nullptr;
    check(factory!=nullptr,"actual factory accepts RP8 SDK version");
    if (!factory) return 1;
    check(factory->GetAdapterCount()>0,"enumerate actual Vulkan adapter");
    WNDCLASSA klass{};klass.lpfnWndProc=procedure;klass.lpszClassName="native-dxvk-device";
    check(RegisterClassA(&klass)!=0,"register actual window class");
    auto window=CreateWindowExA(0,klass.lpszClassName,"DXVK native fixture",WS_VISIBLE,
        20,20,64,64,nullptr,nullptr,nullptr,nullptr);
    check(window!=nullptr,"actual facade provides SDL Vulkan window");
    if (!window) return 1;
    D3DPRESENT_PARAMETERS parameters{};
    parameters.BackBufferWidth=64;parameters.BackBufferHeight=64;
    parameters.BackBufferFormat=D3DFMT_X8R8G8B8;parameters.BackBufferCount=1;
    parameters.SwapEffect=D3DSWAPEFFECT_DISCARD;parameters.hDeviceWindow=window;
    parameters.Windowed=TRUE;parameters.Flags=D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    IDirect3DDevice8* device=nullptr;
    auto result=factory->CreateDevice(0,D3DDEVTYPE_HAL,window,
        D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&parameters,&device);
    check(result>=0 && device,"create real device through SDL3 WSI");
    if (device) {
        D3DCAPS8 caps{};
        check(device->GetDeviceCaps(&caps)>=0 && caps.MaxTextureWidth>=64,"real device capabilities");
        check(device->SetRenderState(D3DRS_LIGHTING,FALSE)>=0,"set original SDK render state");
        DWORD state=9;
        check(device->GetRenderState(D3DRS_LIGHTING,&state)>=0 && !state,"read actual render state");
        DWORD saved=0;
        check(device->CreateStateBlock(D3DSBT_ALL,&saved)>=0,"create actual state block");
        check(device->SetRenderState(D3DRS_LIGHTING,TRUE)>=0,"mutate saved state");
        check(device->ApplyStateBlock(saved)>=0,"restore actual state block");
        check(device->GetRenderState(D3DRS_LIGHTING,&state)>=0 && !state,"state block restores lighting");
        check(device->DeleteStateBlock(saved)>=0,"release state block");
        check(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xff123456,1.f,0)>=0,"clear actual render target");
        IDirect3DSurface8* surface=nullptr;
        check(device->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&surface)>=0 && surface,"get actual back buffer");
        if (surface) {
            D3DLOCKED_RECT lock{};
            const auto locked=surface->LockRect(&lock,nullptr,D3DLOCK_READONLY);
            check(locked>=0 && lock.pBits && lock.Pitch>=64*4,"synchronize GPU back buffer readback");
            if (locked>=0) {
                const auto* pixel=static_cast<const unsigned char*>(lock.pBits);
                check(pixel[0]==0x56 && pixel[1]==0x34 && pixel[2]==0x12,"actual GPU clear color matches bytes");
                check(surface->UnlockRect()>=0,"unlock actual surface");
            }
            surface->Release();
        }
        check(device->Present(nullptr,nullptr,nullptr,nullptr)>=0,"present through actual WSI");
        parameters.BackBufferWidth=80;parameters.BackBufferHeight=48;
        check(SetWindowPos(window,nullptr,0,0,80,48,SWP_NOMOVE|SWP_NOZORDER),"resize actual SDL window");
        check(device->Reset(&parameters)>=0,"reset actual native device after resize");
        device->Release();
    }
    factory->Release();DestroyWindow(window);SDL_Quit();
    check(dlclose(library)==0,"unload explicit factory library reference");
    std::printf("checks=%u failures=%u\n",checks,failures);
    return failures ? 1 : 0;
}
