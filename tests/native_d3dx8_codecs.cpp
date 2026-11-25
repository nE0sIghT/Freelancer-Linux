// Independent encoded image fixtures exercised through the production adapter.
#include <windows.h>
#include "render/d3d8_min.h"
#include "d3dx8tex.h"
#include "native_d3dx8_codec_fixtures.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
#include <unistd.h>

static unsigned failures;
static void check(bool ok, const char* label) {
    if (!ok) ++failures;
    std::printf("%s %s\n", ok ? "OK" : "FAIL", label);
}
static void pixels(IDirect3DSurface8* surface, const CodecFixture& fixture) {
    D3DLOCKED_RECT locked{};
    const auto hr = surface->LockRect(&locked, nullptr, D3DLOCK_READONLY);
    check(hr >= 0 && locked.pBits && locked.Pitch >= 12, "lock actual decoded surface");
    if (hr < 0) return;
    if (locked.pBits && locked.Pitch >= 12) {
        bool equal = true;
        for (unsigned y = 0; y < 2; ++y)
            equal = equal && std::memcmp(static_cast<const unsigned char*>(locked.pBits) +
                y * locked.Pitch, fixture.bgra + y * 12, 12) == 0;
        check(equal, "decoded BGRA matches independent Pillow bytes");
    }
    check(surface->UnlockRect() >= 0, "unlock actual decoded surface");
}
static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    return DefWindowProcA(window, message, w, l);
}
int main(int argc, char** argv) {
    for (const auto& fixture : codec_fixtures) {
        std::printf("Fixture %s\n", fixture.name);
        D3DXIMAGE_INFO info{};
        const auto hr = D3DXGetImageInfoFromFileInMemory(fixture.encoded, fixture.bytes, &info);
        check(hr >= 0 && info.Width == 3 && info.Height == 2 && info.Depth == 1 &&
            info.MipLevels == 1 && info.ResourceType == D3DRTYPE_TEXTURE &&
            info.Format == (fixture.alpha ? D3DFMT_A8R8G8B8 : D3DFMT_R8G8B8) &&
            info.ImageFileFormat == (fixture.jpeg ? D3DXIFF_JPG : D3DXIFF_PNG),
            "source metadata retains channel identity and dimensions");
    }
    if (argc == 1) return failures ? 1 : 0;
    if (argc != 2) return 2;
    auto* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
    const auto create = reinterpret_cast<FnDirect3DCreate8>(dlsym(library, "Direct3DCreate8"));
    auto* factory = create ? create(0x78) : nullptr;
    if (!factory) return 1;
    WNDCLASSA klass{}; klass.lpfnWndProc = procedure; klass.lpszClassName = "native-codecs";
    if (!RegisterClassA(&klass)) return 1;
    auto window = CreateWindowExA(0, klass.lpszClassName, "Native codecs", WS_VISIBLE,
        20, 20, 64, 64, nullptr, nullptr, nullptr, nullptr);
    if (!window) return 1;
    D3DPRESENT_PARAMETERS parameters{};
    parameters.BackBufferWidth = parameters.BackBufferHeight = 64;
    parameters.BackBufferFormat = D3DFMT_X8R8G8B8; parameters.BackBufferCount = 1;
    parameters.SwapEffect = D3DSWAPEFFECT_DISCARD; parameters.Windowed = TRUE;
    parameters.hDeviceWindow = window;
    IDirect3DDevice8* device{};
    const auto created = factory->CreateDevice(0, D3DDEVTYPE_HAL, window,
        D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &parameters, &device);
    if (created < 0 || !device) return 1;
    for (const auto& fixture : codec_fixtures) {
        std::printf("GPU fixture %s\n", fixture.name);
        IDirect3DSurface8* surface{};
        if (device->CreateImageSurface(3, 2, D3DFMT_A8R8G8B8, &surface) < 0 || !surface) return 1;
        const auto loaded = D3DXLoadSurfaceFromFileInMemory(surface, nullptr, nullptr,
            fixture.encoded, fixture.bytes, nullptr, D3DX_FILTER_NONE, 0, nullptr);
        check(loaded >= 0, "load encoded image into real surface");
        if (loaded >= 0) pixels(surface, fixture);
        IDirect3DTexture8* texture{};
        const auto textured = D3DXCreateTextureFromFileInMemory(device, fixture.encoded,
            fixture.bytes, &texture);
        check(textured >= 0 && texture, "default texture creation chooses a supported format");
        if (texture) {
            D3DSURFACE_DESC desc{};
            check(texture->GetLevelDesc(0, &desc) >= 0 && desc.Width == 3 && desc.Height == 2,
                "created texture preserves dimensions");
            if (desc.Format == D3DFMT_A8R8G8B8) {
                IDirect3DSurface8* level{};
                check(texture->GetSurfaceLevel(0, &level) >= 0 && level, "obtain actual texture level");
                if (level) { pixels(level, fixture); level->Release(); }
            } else check(!fixture.alpha && desc.Format == D3DFMT_R8G8B8,
                "source format retained when the device supports it");
            texture->Release();
        }
        char filename[] = "/tmp/fl-codec-roundtrip-XXXXXX";
        const int fd = mkstemp(filename); if (fd < 0) return 1; close(fd);
        check(D3DXSaveSurfaceToFileA(filename, D3DXIFF_PNG, surface, nullptr, nullptr) >= 0,
            "save decoded surface with the real PNG codec");
        std::ifstream savedFile(filename, std::ios::binary);
        const std::vector<unsigned char> savedBytes{std::istreambuf_iterator<char>(savedFile),
            std::istreambuf_iterator<char>()};
        D3DXIMAGE_INFO saved{};
        check(D3DXGetImageInfoFromFileInMemory(savedBytes.data(), savedBytes.size(), &saved) >= 0 &&
            saved.Format == D3DFMT_A8R8G8B8 && saved.ImageFileFormat == D3DXIFF_PNG,
            "saved PNG metadata describes the actual RGBA surface");
        check(D3DXLoadSurfaceFromFileInMemory(surface, nullptr, nullptr, savedBytes.data(), savedBytes.size(), nullptr,
            D3DX_FILTER_NONE, 0, nullptr) >= 0, "reload saved PNG surface");
        pixels(surface, fixture);
        unlink(filename); surface->Release();
    }
    device->Release(); factory->Release(); DestroyWindow(window);
    SDL_Quit(); dlclose(library);
    return failures ? 1 : 0;
}
