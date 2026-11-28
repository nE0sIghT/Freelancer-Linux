// Original client mode selection against actual DALib/RP8, without game DATA.
#include "globals.h"
#include "type_select.h"
#include "space_camera.h"
#include "texture_panels.h"
#include "client_gameobj.h"
#include "common_behavior.h"
#include "common_cobject.h"
#include "client_frame_tick.h"
#include "DALib.h"
#include "font_imp.h"
#include "common_text.h"
#include "perf_options.h"
#include "pixel_format.h"
#include "render/shading.h"
#include "linux_port/client_audio.h"
#include "widescreen.h"
#include "ximage.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

static void require(bool ok, const char* message)
{
    if (!ok) { std::fprintf(stderr, "client display mode: %s\n", message); std::exit(1); }
}

static void check_big_image_results()
{
    std::uint32_t pixels[6]{};
    std::uint32_t format = 0;
    PixelFormatFind(&format, 32, 8, 8, 8, 0);
    FBigImageDesc desc{sizeof(FBigImageDesc), "BigImage", DALib::Pipeline, nullptr,
                       &format, &format, pixels, 3, 2, 3 * sizeof(pixels[0]), nullptr};
    IBigImage2* image = nullptr;
    require(DALib::Dacom->CreateInstance(reinterpret_cast<AGGDESC*>(&desc),
                    reinterpret_cast<void**>(&image)) == GR_OK && image,
            "create tiled image with the actual render pipeline");
    std::uint32_t width[]{0, 0xface}, height[]{0, 0xbeef};
    require(image->GetSize(width, height) == 2 && width[0] == 3 && height[0] == 2
                && width[1] == 0xface && height[1] == 0xbeef,
            "tiled image size writes one word per dimension");
    const float color[]{1.f, 0.5f, 0.f};
    require(image->SetColor(color) == image, "image color setter returns the full interface pointer");
    require(image->GetTileCount() == 1, "image fits on one tile");
    require(image->SetFromBuffer(pixels, &format, 3, 2, 3 * sizeof(pixels[0])) == GR_OK,
            "update a tiled image using a 32-bit format ID");

    const std::uint32_t compressedFormat = 10;
    std::uint32_t result[]{0, 0xface};
    require(DALib::TextureLib->PickGpuFormat(&compressedFormat, result) == GR_OK &&
                result[0] == compressedFormat && result[1] == 0xface,
            "selecting a compressed format writes one word");
    require(DALib::TextureLib->PeekNextGroupId(result) == GR_OK &&
                result[0] > 0 && result[1] == 0xface,
            "querying the next texture group ID writes one word");
    image->Release();
}

static void check_aim_projection()
{
    FSpaceCamera camera;
    SpaceCameraConstruct(&camera);
    const int viewport[]{0, 0, 3439, 1439};
    const auto previousWidth = G_RenderSurfaceWidth;
    const auto previousHeight = G_RenderSurfaceHeight;
    G_RenderSurfaceWidth = 3440;
    G_RenderSurfaceHeight = 1440;
    require(SpaceCameraSetViewport(&camera, viewport), "set ultrawide aim viewport");
    G_RenderSurfaceWidth = previousWidth;
    G_RenderSurfaceHeight = previousHeight;
    constexpr double radians = 0.017453292519943295;
    const double tanY = std::tan(camera.GetFovYDeg() * radians);
    const double tanX = tanY * camera.GetAspect();
    for (const auto [x, y] : {std::pair{0, 0}, std::pair{1720, 0}, std::pair{3439, 1439},
                              std::pair{1660, 712}, std::pair{1795, 192}, std::pair{1768, 1072}})
    {
        float ray[3];
        camera.Unproject(ray, static_cast<float>(x), static_cast<float>(y));
        require(ray[2] < 0.0f && std::abs(ray[0] / -ray[2] - (x / 1720.0 - 1.0) * tanX) < 1e-6 &&
                    std::abs(ray[1] / -ray[2] - (1.0 - y / 720.0) * tanY) < 1e-6,
                "aim ray follows the render projection at the cursor");
    }
}

static void check_clouds_camera_cut()
{
    FSpaceCamera camera{};
    camera.Viewport[3] = 1439;
    FNebulaClouds clouds;
    clouds.PuffCount = 1;
    clouds.VisibilityBudget = 0;
    unsigned char puff[0x54]{};
    puff[0x50] = 1;
    unsigned char* table[]{puff};
    clouds.Puffs = table;

    TexturePanelDrawClouds(&clouds, &camera, nullptr);
    const bool stayedVisible = puff[0x50] == 1;
    camera.FlagBC = 1;
    TexturePanelDrawClouds(&clouds, &camera, nullptr);
    const bool regenerated = puff[0x50] == 0 && puff[0x51] == 1;
    clouds.Puffs = nullptr;
    require(stayedVisible && regenerated, "cloud regeneration follows the camera cut flag");
}

static void check_main_menu_caption_picking()
{
    TextMsgButton button;
    button.Width = 0.25f;
    button.Height = 0.064f; // Old world-space box: 32 font pixels * 0.002.
    button.Position[0] = 0.0f;
    button.Position[1] = 0.1725f;
    button.Position[2] = -1.0f;
    button.Text.LayoutGen = G_FontLayoutGeneration;
    button.Text.ExtentW = 100;
    button.Text.ExtentH = 32;
    FSpaceCamera* const camera = Win3DGetCamera();
    float const savedScale = camera->YScale;
    for (float scale : {2000.0f, 1000.0f})
    {
        camera->YScale = -scale;
        float inside[] = {0.1f, 0.1725f - 16.0f / scale, -1.0f};
        float below[] = {0.1f, 0.1725f - 48.0f / scale, -1.0f};
        require(button.TextWin::HitTest(below), "old caption box extends below text");
        require(button.HitTest(inside), "caption midpoint is clickable");
        require(!button.HitTest(below), "space below caption is not clickable");
    }
    camera->YScale = savedScale;
}

static void check_behavior_direction_reset()
{
    struct RecordingBehavior : Behavior
    {
        int Slot7() override { return 0; }
        void set_direction(const Vector& value) override
        {
            direction = value;
            ++calls;
        }

        Vector direction{1.f, 2.f, 3.f};
        int calls = 0;
    };

    struct OwnerWithoutModel : FClientLootGameobj
    {
        int get_hardpoint(const char*, Vector*, Matrix*) const override { return -2; }
    } owner;
    owner.Object = new CLoot;
    owner.Object->AddRef();
    IBehaviorManager manager(&owner);
    auto* behavior = new RecordingBehavior;
    delete manager.BehaviorDispatchTable[1];
    manager.BehaviorDispatchTable[1] = behavior;

    manager.CurrentBehaviorIndex = 1;
    manager.LastCommandedDirection = {1.f, 2.f, 3.f};
    manager.reset_current_behavior_direction();
    require(behavior->calls == 1, "only the active behavior receives a direction reset");
    require(behavior->direction.x == 0.f && behavior->direction.y == 0.f
            && behavior->direction.z == 0.f, "active behavior receives a zero direction");
    require(manager.BehaviorDirty == 1 && manager.LastCommandedDirection.x == 0.f
            && manager.LastCommandedDirection.y == 0.f && manager.LastCommandedDirection.z == 0.f,
            "direction reset clears the cached direction and marks it dirty");

    manager.CurrentBehaviorIndex = -1;
    manager.TickSuppressedFlag = 1;
    manager.BehaviorDirty = 0;
    manager.LastCommandedDirection = {4.f, 5.f, 6.f};
    manager.reset_current_behavior_direction();
    require(behavior->calls == 1, "only the active behavior receives a direction reset");
    require(manager.BehaviorDirty == 1 && manager.LastCommandedDirection.x == 0.f
            && manager.LastCommandedDirection.y == 0.f && manager.LastCommandedDirection.z == 0.f,
            "direction reset clears the cached direction and marks it dirty");
}

int main(int argc, char** argv)
{
    check_clouds_camera_cut();
    check_behavior_direction_reset();
    check_main_menu_caption_picking();
    require(argc == 2, "module directory");
    std::filesystem::current_path(std::filesystem::absolute(argv[1]));
    require(SDL_Init(SDL_INIT_VIDEO), "SDL video initialization");
    WNDCLASSA klass{};
    klass.lpszClassName = "client-display-acceptance";
    klass.lpfnWndProc = DefWindowProcA;
    require(RegisterClassA(&klass), "native window class");
    HWND window = CreateWindowExA(0, klass.lpszClassName, "client display fixture",
        WS_VISIBLE, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    require(window, "native window");
    std::string error;
    require(fl_port::initialize_client_audio(error), "synthetic audio device");
    require(DALib::Startup(window, "DACOM.INI"), "actual DALib startup");
    require(DALib::Pipeline->Startup(nullptr) == GR_OK, "actual RP8 startup");
    constexpr std::uint32_t guard = 0x12345678;
    std::uint32_t ability[]{1, guard};
    require(DALib::Pipeline->QueryDeviceAbility(3, ability) == GR_OK &&
                ability[0] == 0 && ability[1] == guard,
        "native video memory is unknown before device creation and occupies one word");
    require(DALib::Pipeline->QueryDeviceAbility(4, ability) == GR_OK &&
                ability[0] != 0 && ability[1] == guard,
        "hardware transform capability occupies one word");
    const auto* textureDetail = FindPerfOption("high_detail_textures");
    std::uint32_t textureLimit[]{0, guard};
    textureDetail->Apply(0.f);
    require(DALib::TextureLib->GetGenericSlot(4, textureLimit) == GR_OK &&
                textureLimit[0] == 128 && textureLimit[1] == guard,
        "low texture detail keeps the mip limit");
    textureDetail->Apply(1.f);
    require(DALib::TextureLib->GetGenericSlot(4, textureLimit) == GR_OK &&
                textureLimit[0] == 0 && textureLimit[1] == guard,
        "unknown native video memory keeps the selected high texture detail");
    DisplaySettings mode{};
    require(SelectInitialRenderMode(window, &mode, 0), "original initial windowed mode ladder");
    require(g_display.width == 1024 && g_display.height == 768 && g_display.color_bpp == 32,
        "unknown native memory must select a 32-bit 1024x768 initial surface");
    require(WidescreenHorPlusScale(1024) == 1.0, "4:3 keeps the original camera angle");
    check_big_image_results();

    for (const auto [width, height] : {std::pair{1280, 720}, std::pair{1512, 648}})
    {
        DisplaySettings wide = g_display;
        wide.width = width;
        wide.height = height;
        require(SetRenderModeWithFallback(window, &wide), "apply wide windowed mode");
        require(G_RenderSurfaceWidth == width && G_RenderSurfaceHeight == height,
            "selected mode updates the camera surface");
        const double expected = width == 1280 ? 4.0 / 3.0 : 7.0 / 4.0;
        require(std::abs(WidescreenHorPlusScale(width) - expected) < 1e-9,
            "full-width camera expands horizontally for the selected aspect");
        require(WidescreenHorPlusScale(width / 2) == 1.0,
            "embedded camera keeps the original field of view");
    }
    check_aim_projection();
    // Xvfb's 24-bit desktop has no usable legacy 800x600x16 fullscreen rung.
    DisplaySettings legacy{};
    legacy.width = 773;
    legacy.height = 517;
    legacy.color_bpp = 16;
    legacy.depth_bpp = -1;
    legacy.refresh_rate = 60;
    legacy.interval = 1;
    legacy.buffer_count = 2;
    legacy.fullscreen = 1;
    require(SelectInitialRenderMode(window, &legacy, 1),
        "unavailable legacy fullscreen modes recover to a windowed device");
    require(g_display.width == 773 && g_display.height == 517 &&
        g_display.color_bpp == 32 && !g_display.fullscreen,
        "windowed recovery keeps requested dimensions and uses desktop color");
    ClientWndProc(window, WM_ACTIVATEAPP, FALSE, 0);
    require(!ClientAppIsActive(), "windowed focus loss clears input activation");
    require(ClientPresentAllowed(), "windowed focus loss keeps the main loop running");
    require(BeginClientRenderFrame(), "windowed focus loss allows a new frame");
    require(RenderMgrFrameReady(), "windowed focus loss keeps an active frame ready");
    EndClientRenderFrame();
    require(G_bRenderPostCreate, "windowed frame presents while input is inactive");
    ClientWndProc(window, WM_ACTIVATEAPP, TRUE, 0);
    require(ClientAppIsActive(), "windowed focus regain restores input activation");
    MSG visibility{};
    while (PeekMessageA(&visibility, window, WM_SHOWWINDOW, WM_SHOWWINDOW, PM_REMOVE)) {}
    auto* sdl_window = reinterpret_cast<SDL_Window*>(window);
    const SDL_PropertiesID properties = SDL_GetWindowProperties(sdl_window);
    const auto surface = SDL_GetPointerProperty(
        properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
    ApplyGameWindowLayout(window, true, 1024, 768);
    ApplyGameWindowLayout(window, false, 773, 517);
    while (PeekMessageA(&visibility, window, WM_SHOWWINDOW, WM_SHOWWINDOW, PM_REMOVE))
        require(visibility.wParam != 0, "changing video layout keeps the live window mapped");
    require(!surface || SDL_GetPointerProperty(
        properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr) == surface,
        "changing video layout preserves the Wayland surface used by Vulkan");
    require(BeginClientRenderFrame(), "frame begins after changing the window layout");
    EndClientRenderFrame();
    require(G_bRenderPostCreate, "frame presents after changing the window layout");
    RequestGameExit(window);
    MSG quit{};
    require(PeekMessageA(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) &&
        quit.message == WM_QUIT, "game exit queues shutdown");
    require(IsWindow(window), "window survives until the renderer is released");
    // These client caches are created by RenderMgrCreateBuffers. Follow the
    // client exit order before releasing its underlying pipeline.
    FontShutdown();
    ShutdownRichText();
    DALib::Shutdown(window);
    fl_port::shutdown_client_audio();
    DestroyWindow(window);
    SDL_Quit();
    std::puts("original client unknown-memory initial mode passed");
}
