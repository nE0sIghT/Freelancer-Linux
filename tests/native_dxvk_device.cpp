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
#if defined(FL_TEST_D3DX8)
#include "d3dx8tex.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include <unistd.h>

static void check_plain_sources(IDirect3DDevice8* device)
{
    IDirect3DSurface8* destination = nullptr;
    check(device->CreateImageSurface(1, 1, D3DFMT_A8R8G8B8, &destination) >= 0 && destination,
          "create actual plain-format conversion destination");
    if (!destination) return;
    const RECT rectangle{0, 0, 1, 1};
    const std::uint32_t xrgb = 0x00123456;
    const std::uint16_t x1rgb = 0x7c00;
    const unsigned char indexed = 2;
    std::array<PALETTEENTRY, 256> palette{};
    palette[2] = PALETTEENTRY{0x12, 0x34, 0x56, 0xff};
    struct Source { D3DFORMAT format; const void* bits; UINT pitch;
                    const PALETTEENTRY* palette; std::uint32_t expected; };
    const Source sources[] = {
        {D3DFMT_X8R8G8B8, &xrgb, 4, nullptr, 0xff123456},
        {D3DFMT_X1R5G5B5, &x1rgb, 2, nullptr, 0xffff0000},
        {D3DFMT_P8, &indexed, 1, palette.data(), 0xff123456},
    };
    for (const auto& source : sources) {
        const auto loaded = D3DXLoadSurfaceFromMemory(destination, nullptr, nullptr,
            source.bits, source.format, source.pitch, source.palette, &rectangle,
            D3DX_FILTER_NONE, 0);
        check(loaded >= 0, "accept actual RP8 opaque/paletted source format");
        if (loaded < 0) continue;
        D3DLOCKED_RECT lock{};
        const auto result = destination->LockRect(&lock, nullptr, D3DLOCK_READONLY);
        check(result >= 0 && lock.pBits, "read converted opaque/paletted source");
        if (result >= 0 && lock.pBits) {
            std::uint32_t pixel = 0;
            std::memcpy(&pixel, lock.pBits, sizeof(pixel));
            check(pixel == source.expected, "opaque/paletted conversion preserves RGB and alpha");
        }
        if (result >= 0) check(destination->UnlockRect() >= 0, "unlock converted source");
    }
    check(D3DXLoadSurfaceFromMemory(destination, nullptr, nullptr, &indexed,
          D3DFMT_P8, 1, nullptr, &rectangle, D3DX_FILTER_NONE, 0) < 0,
          "missing palette fails explicitly instead of fabricating black pixels");
    destination->Release();
}

static void check_texture_formats(IDirect3DDevice8* device)
{
    struct Format {
        D3DFORMAT value;
        std::array<std::uint32_t, 4> masks;
        std::array<std::uint16_t, 4> pixels;
    };
    const Format formats[] = {
        {D3DFMT_A4R4G4B4, {0x0f00, 0x00f0, 0x000f, 0xf000},
            {0x1f0a, 0x2c84, 0x4135, 0x87b2}},
        {D3DFMT_A1R5G5B5, {0x7c00, 0x03e0, 0x001f, 0x8000},
            {0xfc07, 0x001f, 0xbfA3, 0x7c1f}},
        {D3DFMT_R5G6B5, {0xf800, 0x07e0, 0x001f, 0},
            {0xf9ff, 0x0fe0, 0x7803, 0x1841}},
    };
    for (const auto& format : formats) {
        IDirect3DSurface8* surface = nullptr;
        check(device->CreateImageSurface(2, 2, format.value, &surface) >= 0 && surface,
              "create actual supported 16-bit surface");
        if (!surface) continue;
        // Select a 2x2 interior from a padded 4x3 source, not its first bytes.
        std::array<unsigned char, 36> source{};
        source.fill(0xa5);
        for (unsigned y = 0; y != 2; ++y)
            for (unsigned x = 0; x != 2; ++x)
                std::memcpy(source.data() + (y + 1) * 12 + (x + 1) * 2,
                            &format.pixels[y * 2 + x], 2);
        const RECT rectangle{1, 1, 3, 3};
        check(D3DXLoadSurfaceFromMemory(surface, nullptr, nullptr, source.data(),
              format.value, 12, nullptr, &rectangle, D3DX_FILTER_NONE, 0) >= 0,
              "upload padded off-origin 16-bit source");
        D3DLOCKED_RECT lock{};
        const auto readback = surface->LockRect(&lock, nullptr, D3DLOCK_READONLY);
        check(readback >= 0 && lock.pBits && lock.Pitch >= 4, "read actual uploaded bytes");
        if (readback >= 0) {
            for (unsigned y = 0; y != 2; ++y)
                check(std::memcmp(static_cast<const unsigned char*>(lock.pBits) + y * lock.Pitch,
                                  format.pixels.data() + y * 2, 4) == 0,
                      "uploaded channel and alpha bits match");
            check(surface->UnlockRect() >= 0, "unlock uploaded surface");
        }
        char filename[] = "/tmp/fl-d3dx8-roundtrip-XXXXXX";
        const int file = mkstemp(filename);
        check(file >= 0, "create synthetic DDS output");
        if (file < 0) { surface->Release(); continue; }
        close(file);
        check(D3DXSaveSurfaceToFileA(filename, D3DXIFF_DDS, surface, nullptr, nullptr) >= 0,
              "save real surface as standard DDS");
        std::ifstream input(filename, std::ios::binary);
        const std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(input), {}};
        input.close();
        unlink(filename);
        check(bytes.size() == 136, "DDS header and 16-bit payload have exact size");
        if (bytes.size() == 136) {
            for (unsigned channel = 0; channel != 4; ++channel) {
                std::uint32_t mask = 0;
                std::memcpy(&mask, bytes.data() + 92 + channel * 4, 4);
                check(mask == format.masks[channel], "saved DDS uses standard channel masks");
            }
            D3DXIMAGE_INFO info{};
            check(D3DXGetImageInfoFromFileInMemory(bytes.data(), bytes.size(), &info) >= 0 &&
                  info.Format == format.value && info.Width == 2 && info.Height == 2,
                  "decode saved standard DDS metadata");
            IDirect3DTexture8* texture = nullptr;
            check(D3DXCreateTextureFromFileInMemory(device, bytes.data(), bytes.size(), &texture) >= 0 &&
                  texture, "create actual GPU texture from saved DDS");
            if (texture) {
                const auto locked = texture->LockRect(0, &lock, nullptr, D3DLOCK_READONLY);
                check(locked >= 0 && lock.pBits && lock.Pitch >= 4, "read reloaded GPU texture");
                if (locked >= 0) {
                    for (unsigned y = 0; y != 2; ++y)
                        check(std::memcmp(static_cast<const unsigned char*>(lock.pBits) + y * lock.Pitch,
                                          format.pixels.data() + y * 2, 4) == 0,
                              "DDS GPU roundtrip preserves channel and alpha bits");
                    check(texture->UnlockRect(0) >= 0, "unlock reloaded GPU texture");
                }
                texture->Release();
            }
        }
        surface->Release();
    }
}
#endif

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
#if defined(FL_TEST_D3DX8)
        check_texture_formats(device);
        check_plain_sources(device);
#endif
        device->Release();
    }
    factory->Release();DestroyWindow(window);SDL_Quit();
    check(dlclose(library)==0,"unload explicit factory library reference");
    std::printf("checks=%u failures=%u\n",checks,failures);
    return failures ? 1 : 0;
}
