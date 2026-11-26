// PLAN crash-followup-v2 item 2: font / error-modal consumer acceptance.
//
// Drives the production NN_Error modal (the desktop crash chain's consumer: NnError::Create ->
// CreateTextControl("SubHeader"...) -> NnTextControl::SetText -> NnError::Draw ->
// Win3DDrawChildren -> NnTextControl::Draw -> FontStringChildCount -> FontStringRebuild ->
// FontStringWordWrap -> FontImp::GetGlyphAdvance -> GetCharWidthW) against the real RP8 device.
// The wrapped lines are heap wide strings: FontStringWordWrap stores each line through
// AllocWideBytes / ReallocWide, and FHudWideText grows through WideTextReserve. Both must own
// sizeof(wchar_t)-sized elements for the host wchar_t, and the consumer sequence must repeat,
// go empty, change font and tear down under the sanitizers.
//
// This is a synthetic harness: it loads the DACOM modules from the build, points the DATA root
// at a temporary directory holding one generated fonts ini, and uses the system DejaVu Sans.
// It never runs game DATA, a menu, a campaign, LoginToServer or the original WinMain.

#include "DALib.h"
#include "RP8.h"
#include "dacom.h"
#include "dacom_iids.h"
#include "engine/engbase.h"
#include "render/rendcomp.h"
#include "render/shading.h"
#include "alchemy.h"
#include "system.h"
#include "font_atlas.h"
#include "font_imp.h"
#include "font_string.h"
#include "game_options.h"
#include "globals.h"
#include "linux_port/module_loader.h"
#include "nn_error.h"
#include "nn_text_control.h"
#include "pixel_format.h"
#include "render/IRenderPipeline.h"
#include "screen_quad_state.h"
#include "win3d.h"
#include "win3d_immediate.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    void require(bool condition, const char* message)
    {
        if (!condition) {
            std::fprintf(stderr, "native font modal: %s\n", message);
            std::abort();
        }
    }

    void query_facet(IRenderPipeline* pipeline, const char* iid, IDAComponent** out)
    {
        IDAComponent* facet = nullptr;
        require(pipeline->QueryInterface(iid, reinterpret_cast<void**>(&facet)) == GR_OK && facet,
                "actual RP8 facet");
        *out = facet;
    }

    void release_facet(IDAComponent* facet, const char* message)
    {
        // RP8's FDirectX8 answers every facet QI with the same controlling object
        // (QueryLocal casts this to each interface), so the five facet references share one
        // refcount; each release must succeed (count stays > 0) and the final
        // pipeline->Release() must take it to zero.
        require(facet->Release() > 0, message);
    }

    // One [TrueType] section per modal style nickname, all on the system DejaVu Sans face.
    void write_fonts_ini(const std::filesystem::path& file)
    {
        std::ofstream out(file);
        require(out.is_open(), "open generated fonts ini");
        const char* const nicknames[] = {"Normal", "SubHeader", "PageHeader", "ButtonText"};
        for (const char* const nickname : nicknames) {
            out << "[TrueType]\n"
                << "nickname = " << nickname << "\n"
                << "font = DejaVu Sans\n"
                << "fixed_height = 0.04\n";
        }
        out.close();
    }

    // A long mixed-script message with breakable words: Latin, Cyrillic and Greek, so the
    // wrap loop measures every script through FontImp::GetGlyphAdvance.
    const wchar_t* modal_message()
    {
        return L"Unable to establish a connection to the selected server.  "
               L"Please verify the address and try again: "
               L"\u0421\u043e\u0435\u0434\u0438\u043d\u0435\u043d\u0438\u0435 \u043d\u0435 "
               L"\u0443\u0441\u0442\u0430\u043d\u043e\u0432\u043b\u0435\u043d\u043e \u2014 "
               L"\u03b1\u03b2\u03b3\u03b4\u03b5\u03b6\u03b7\u03b8\u03b9\u03ba \u03bb\u03bc"
               L"\u03bd\u03be\u03bf\u03c0\u03c1\u03c2\u03c3\u03c4\u03c5\u03c6";
    }

    unsigned long count_nonblack(const std::uint32_t* lock, unsigned width, unsigned height,
                                 unsigned stride)
    {
        const auto* pixels = reinterpret_cast<const unsigned char*>(
            static_cast<std::uintptr_t>(lock[3]));
        unsigned long nonblack = 0;
        for (unsigned y = 0; y < height; ++y) {
            const auto* row = pixels + y * stride;
            for (unsigned x = 0; x < width; ++x) {
                const auto* pixel = row + x * 4u;
                if (pixel[0] > 8u || pixel[1] > 8u || pixel[2] > 8u) {
                    ++nonblack;
                }
            }
        }
        return nonblack;
    }
}

#if defined(__SANITIZE_ADDRESS__) || (defined(__has_feature) && __has_feature(address_sanitizer))
#include <sanitizer/lsan_interface.h>
#define FL_HAS_LSAN 1
#endif

int main(int argc, char** argv)
{
    require(argc == 2, "usage: native-font-modal <bin directory>");
    const std::filesystem::path directory(argv[1]);

    auto dacom = fl_port::load_module(directory / "libdacom.so");
    require(bool(dacom), "load actual DACOM");
    auto* manager = DACOM_Acquire();
    require(manager != nullptr, "actual component manager");

    const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + directory.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nRP8.dll\nEngBase.dll\nsystem.dll\n"
        "Deformable2.dll\nShading.dll\nRendComp.dll\nalchemy.dll\nximage.dll\nflmaterials.dll\n"
        "[NativeRP8Acceptance]\nFPU_PRESERVE=1\nLOCKABLE_BACKBUFFER=1\n"
        "[System]\nDirectX8\nVMeshLibrary\nTextureLibrary\nMaterialAnimation\nMaterialBatcher\n"
        "[Engine]\nAnimation\nHardpoint\nDeformable\nRenderManager\nFLAppearance\nVMeshWire\n"
        "[RenderManager]\nVMesh\nTriMesh\nSphereMesh\n"
        "[TriMesh]\ntristrips = 0\n"
        "[RenderPipeline]\nMGSDB= FLConfigDatabase.txt\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK,
            "load actual RP8 with strict native dependency closure");

    FRp8AggDesc descriptor{sizeof(FRp8AggDesc), kRp8ComponentName, nullptr, nullptr,
                           "NativeRP8Acceptance"};
    IRenderPipeline* pipeline = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&descriptor),
                                    reinterpret_cast<void**>(&pipeline)) == GR_OK && pipeline,
            "create actual native RP8 object");

    IAggregateComponent* aggregate = nullptr;
    require(pipeline->QueryInterface(Iids::AggregateComponent,
                                     reinterpret_cast<void**>(&aggregate)) == GR_OK && aggregate,
            "actual RP8 aggregate facet");
    require(aggregate->Initialize() == GR_OK, "actual RP8 property/math initialization");
    aggregate->Release();
    require(pipeline->Startup(nullptr) == GR_OK, "actual RP8 Startup");

    unsigned modes = 0;
    require(pipeline->GetDisplayModeCount(&modes) == GR_OK && modes, "actual RP8 display modes");

    WNDCLASSA klass{};
    klass.lpszClassName = "native-font-modal";
    klass.lpfnWndProc = DefWindowProcA;
    require(RegisterClassA(&klass) != 0, "register real window class");
    HWND window = CreateWindowExA(0, klass.lpszClassName, "native font modal", WS_VISIBLE, 20,
                                  20, 640, 480, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "actual SDL window");

    FRp8Mode mode{};
    mode.Field00 = -1;
    mode.Width = 640;
    mode.Height = 480;
    mode.Format = -1;
    mode.WantedZ = 16;
    mode.WantedStencil = 0;
    mode.Interval = 1;
    mode.BufferCount = 2;
    require(pipeline->CreateBuffers(window, reinterpret_cast<int*>(&mode), nullptr) == GR_OK,
            "actual RP8 CreateBuffers 640x480");
    Win3DSetViewportSize(640, 480);

    std::vector<unsigned char> raw(offsetof(FClientCommandLine, Buffer), 0);
    std::memset(raw.data(), 0, raw.size());
    auto* command_line = reinterpret_cast<FClientCommandLine*>(raw.data());
    LoadStartupConfig(&g_display, command_line);
    require(GetGameOption(kGameOptText) != 0, "startup config enables the TEXT option");
    require(GetGameOption(kGameOptInterfaceGroup) != 0, "startup config enables [INTERFACE]");
    require(GetGameOption(kGameOptNeuronet) != 0, "startup config enables NEURONET");
    require(GetGameOption(kGameOptDrawTextControls) != 0,
            "startup config enables DRAW TEXT CONTROLS");

    IDAComponent* pipe_component = nullptr;
    IDAComponent* draw_facet = nullptr;
    IDAComponent* ib_facet = nullptr;
    IDAComponent* vb_facet = nullptr;
    IDAComponent* vb_manager_facet = nullptr;
    query_facet(pipeline, Iids::RenderPipeline8B, &pipe_component);
    query_facet(pipeline, Iids::RPDraw, &draw_facet);
    query_facet(pipeline, Iids::RPIndexBuffer, &ib_facet);
    query_facet(pipeline, Iids::RPVertexBuffer, &vb_facet);
    query_facet(pipeline, Iids::VertexBufferManager, &vb_manager_facet);

    DALib::Pipeline = static_cast<IRenderPipeline*>(pipe_component);
    DALib::RPDraw = static_cast<IRPDraw*>(draw_facet);
    DALib::RPIndexBuffer = static_cast<IRPIndexBuffer*>(ib_facet);
    DALib::RPVertexBuffer = static_cast<IRPVertexBuffer*>(vb_facet);
    DALib::VertexBuffer = static_cast<IVertexBufferManager*>(vb_manager_facet);

    require(DALib::RPDraw != nullptr && DALib::RPIndexBuffer != nullptr &&
                DALib::RPVertexBuffer != nullptr && DALib::VertexBuffer != nullptr,
            "all DALib render facets acquired");

    // Actual Engine and SystemContainer (the native_engine_aggregation recipe).  The modal's
    // static Frame mesh loads through DALib::Engine; missing assets must fail gracefully.
    FAGGDESC14 system_desc{sizeof(FAGGDESC14), "SystemContainer", nullptr, nullptr, 0};
    IDAComponent* system_object = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&system_desc),
                                    reinterpret_cast<void**>(&system_object)) == GR_OK &&
                system_object,
            "actual SystemContainer creation");
    IAggregateComponent* system_aggregate = nullptr;
    require(system_object->QueryInterface(Iids::AggregateComponent,
                                          reinterpret_cast<void**>(&system_aggregate)) == GR_OK &&
                system_aggregate,
            "system aggregate facet");
    require(system_aggregate->Initialize() == GR_OK, "system initialization");
    system_aggregate->Release();
    ISystemContainer* system = nullptr;
    require(system_object->QueryInterface(Iids::SystemContainer,
                                          reinterpret_cast<void**>(&system)) == GR_OK &&
                system,
            "system container interface");
    system_object->Release();
    require(system->LoadSystemComponents() == GR_OK, "actual system component group");
    IDAComponent* const system_component = static_cast<IDAComponent*>(system);
    require(system_component->QueryInterface(Iids::TextureLibrary2,
                                             reinterpret_cast<void**>(&DALib::TextureLib)) ==
                    GR_OK && DALib::TextureLib != nullptr,
            "actual TextureLibrary2 facet");
    require(system_component->QueryInterface(Iids::VMeshLibrary,
                                             reinterpret_cast<void**>(&DALib::VMeshLibrary)) ==
                    GR_OK && DALib::VMeshLibrary != nullptr,
            "actual VMeshLibrary facet");
    system_component->QueryInterface(Iids::MaterialLibrary,
                                     reinterpret_cast<void**>(&DALib::MaterialLib));
    system_component->QueryInterface(Iids::MaterialBatcher2,
                                     reinterpret_cast<void**>(&DALib::MaterialBatcher));
    system_component->QueryInterface(Iids::MatAnimLibrary,
                                     reinterpret_cast<void**>(&DALib::MatAnimLibrary));
    system_component->QueryInterface(Iids::Alchemy, reinterpret_cast<void**>(&DALib::Alchemy));
    system_component->QueryInterface(Iids::FxRuntime,
                                     reinterpret_cast<void**>(&DALib::FxRuntime));
    AGGDESC engine_desc{sizeof(AGGDESC), "Engine"};
    IEngine* engine = nullptr;
    require(manager->CreateInstance(&engine_desc, reinterpret_cast<void**>(&engine)) == GR_OK &&
                engine,
            "actual Engine creation");
    require(engine->LoadEngineComponents(system) == GR_OK, "actual engine component walk");
    DALib::Engine = engine;

    require(pipeline->SetPipelineState(8, 0xff000000) == GR_OK &&
            pipeline->SetPipelineState(9, 0x3f800000) == GR_OK &&
            pipeline->ClearBuffers(1, nullptr) == GR_OK,
            "clear actual RP8 target black");
    require(pipeline->SetRenderState(D3DRS_LIGHTING, FALSE) == GR_OK &&
            pipeline->SetRenderState(D3DRS_ZENABLE, FALSE) == GR_OK &&
            pipeline->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE) == GR_OK &&
            pipeline->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE) == GR_OK,
            "configure actual RP8 UI drawing states");

    std::uint32_t baseline[5]{};
    require(pipeline->LockBuffer(baseline) == GR_OK && baseline[0] == 640 && baseline[1] == 480 &&
            baseline[2] >= 640 * 4u && baseline[3],
            "baseline framebuffer lock");
    const unsigned long baseline_nonblack =
        count_nonblack(baseline, 640, 480, baseline[2]);
    require(pipeline->UnlockBuffer() == GR_OK, "baseline framebuffer unlock");
    require(baseline_nonblack == 0, "baseline framebuffer is black before the modal");

    // Font subsystem: reset, then the production LoadFonts path through the actual ReadFile
    // DOS filesystem rooted at a temporary directory holding the generated fonts ini.
    FontDeviceReset();
    require(G_FontLayoutGeneration != 0, "font layout generation advanced");

    char temporary[] = "/tmp/fl-font-modal-XXXXXX";
    const char* const made = mkdtemp(temporary);
    require(made != nullptr, "create the temporary data root");
    const std::filesystem::path data_root(made);
    write_fonts_ini(data_root / "fonts.ini");
    DALib::Dacom = manager; // same host-side binding as the other production-DALib tests
    DALib::OpenData(data_root.string().c_str());
    require(DALib::Data != nullptr, "actual ReadFile data file system");
    require(LoadFonts("fonts.ini", nullptr) == 4,
            "actual LoadFonts realizes all four modal styles");
    require(FindMenuFontImp("SubHeader") != nullptr, "FindMenuFontImp finds SubHeader");
    require(FindMenuFontImp("PageHeader") != nullptr, "FindMenuFontImp finds PageHeader");

    // Production interface-manager startup (sole retail caller: InitializeEngine,
    // engine_init.cpp:937).  Wire control draws (NnError's frame) add lines to the
    // Win3DImmedBatch line batchers, whose staging buffers exist only after this point.
    Win3DStartupManager(640, 480);

    // The modal, exactly as the connect-failure path builds it: ctor, then Create.
    NnError* const dialog = new NnError();
    require(dialog->Create(nullptr, nullptr), "actual NnError::Create");
    require(dialog->Text != nullptr, "NnError::Create made the Text control");
    NnTextControl* const text = static_cast<NnTextControl*>(dialog->Text);
    FFontString* const text_font = text->GetFontString();
    require(text_font != nullptr, "Text control has the Font::String");
    require(text_font->bMultiLine == 1, "NnError makes the message Font::String multi-line");
    require(text_font->FontIface != nullptr, "Init bound the SubHeader font");

    // Consumer 1: set a long mixed-script message and draw the modal.  The draw walk reaches
    // NnTextControl::Draw, which rebuilds the layout: FontStringRebuild takes the multi-line
    // path through FontStringWordWrap, which stores every wrapped line as a heap wide string.
    text->SetText(modal_message());
    require(pipeline->BeginScene() == GR_OK, "begin actual RP8 scene");
    dialog->Draw();
    ScreenQuadFlush(pipeline, G_ScreenQuadCurrentListKey);
    require(pipeline->EndScene() == GR_OK, "end actual RP8 scene");

    int extent[2]{};
    require(FontStringGetExtent(text_font, extent) == extent && extent[0] > 0 && extent[1] > 0,
            "wrapped modal message has positive extents");
    const int wrapped_lines = FontStringChildCount(text_font);
    require(wrapped_lines >= 2, "multi-line wrap produced several wrapped line children");

    std::uint32_t painted[5]{};
    require(pipeline->LockBuffer(painted) == GR_OK && painted[3],
            "modal framebuffer lock");
    const unsigned long painted_nonblack = count_nonblack(painted, 640, 480, painted[2]);
    require(pipeline->UnlockBuffer() == GR_OK, "modal framebuffer unlock");
    require(painted_nonblack > baseline_nonblack,
            "actual NnError::Draw paints modal pixels to the RP8 target");

    // Consumer 2: repeated draws and rebuilds.  Forcing the layout stale each time must
    // re-wrap without leaking or corrupting the line buffers.
    for (int pass = 0; pass < 4; ++pass) {
        text_font->LayoutGen = 0;
        require(FontStringChildCount(text_font) == wrapped_lines,
                "forced re-wrap reproduces the same line count");
        require(pipeline->BeginScene() == GR_OK, "begin re-wrap scene");
        dialog->Draw();
        ScreenQuadFlush(pipeline, G_ScreenQuadCurrentListKey);
        require(pipeline->EndScene() == GR_OK, "end re-wrap scene");
    }

    // Consumer 3: empty text, then a short single line, each through a full draw.
    text->SetText(L"");
    require(FontStringChildCount(text_font) == 0, "empty modal text has no line children");
    require(pipeline->BeginScene() == GR_OK, "begin empty-text scene");
    dialog->Draw();
    ScreenQuadFlush(pipeline, G_ScreenQuadCurrentListKey);
    require(pipeline->EndScene() == GR_OK, "end empty-text scene");

    text->SetText(L"\u041e\u041a \u039f\u03ba");
    require(FontStringChildCount(text_font) == 1, "short text wraps to one line child");
    require(pipeline->BeginScene() == GR_OK, "begin single-line scene");
    dialog->Draw();
    ScreenQuadFlush(pipeline, G_ScreenQuadCurrentListKey);
    require(pipeline->EndScene() == GR_OK, "end single-line scene");

    // Consumer 4: font select and release on a live, already-wrapped control.
    text->SetFontByName("Normal");
    require(text_font->FontIface == FindMenuFontImp("Normal"),
            "SetFontByName swapped the modal font");
    text->SetText(modal_message());
    require(FontStringChildCount(text_font) >= 2,
            "re-wrap with the swapped font still produces wrapped lines");
    require(pipeline->BeginScene() == GR_OK, "begin font-swap scene");
    dialog->Draw();
    ScreenQuadFlush(pipeline, G_ScreenQuadCurrentListKey);
    require(pipeline->EndScene() == GR_OK, "end font-swap scene");

    // A box narrower than its first glyph must still consume text and return.
    const int saved_scale_key = text_font->ScaleKey;
    text->SetText(L"ABC");
    text_font->ScaleKey = 0;
    text_font->LayoutGen = 0;
    require(FontStringChildCount(text_font) == 3, "zero-width wrap consumes one glyph per line");
    text_font->ScaleKey = saved_scale_key;
    text_font->LayoutGen = 0;

    // Consumer 5: the free-standing FHudWideText primitives the modal and login warnings use.
    // WideTextReserve grows, WideTextAssign copies a wide string, both under the host wchar_t.
    {
        FHudWideText head = {nullptr, 0};
        WideTextReserve(&head, 8u);
        require(head.Text != nullptr && head.Capacity == 8u, "WideTextReserve first allocation");
        for (unsigned capacity : {8u, 32u}) {
            WideTextReserve(&head, capacity);
            std::wmemset(head.Text, L'X', capacity - 1);
            head.Text[capacity - 1] = 0;
            require(std::wcslen(head.Text) == capacity - 1,
                    "reserved capacity holds native wide characters");
        }
        WideTextAssign(&head, modal_message(), 0xffffffffu);
        require(std::wcscmp(head.Text, modal_message()) == 0,
                "WideTextAssign round-trips the mixed-script message");
        WideTextAssign(&head, L"\u0410", 1u);
        require(head.Text[0] == L'\u0410' && head.Text[1] == L'\0',
                "WideTextAssign truncates to the requested length");
        WideTextFree(&head);
    }

    // Teardown: the production Win3D delete walk (slot 10 Destroy then the deleting dtor on
    // every child and the modal), then the font subsystem shutdown and the RP8 teardown.
    Win3DDeleteTree(dialog);
    Win3DShutdownManager();
    FontShutdown();
    DALib::CloseData();
    if (DALib::FxRuntime != nullptr)
        DALib::FxRuntime->Release();
    if (DALib::Alchemy != nullptr)
        DALib::Alchemy->Release();
    if (DALib::MatAnimLibrary != nullptr)
        DALib::MatAnimLibrary->Release();
    if (DALib::MaterialBatcher != nullptr)
        DALib::MaterialBatcher->Release();
    if (DALib::MaterialLib != nullptr)
        DALib::MaterialLib->Release();
    DALib::VMeshLibrary->Release();
    DALib::TextureLib->Release();
    DALib::FxRuntime = nullptr;
    DALib::Alchemy = nullptr;
    DALib::MatAnimLibrary = nullptr;
    DALib::MaterialBatcher = nullptr;
    DALib::MaterialLib = nullptr;
    DALib::VMeshLibrary = nullptr;
    DALib::TextureLib = nullptr;
    DALib::Engine = nullptr;
    engine->Release();
    system->Release();

    require(pipeline->DestroyGpuResources() == GR_OK, "actual RP8 destroy resources");
    require(pipeline->ShutdownPipeline() == GR_OK, "actual RP8 ShutdownPipeline");

    release_facet(pipe_component, "release pipeline facet");
    release_facet(draw_facet, "release RPDraw facet");
    release_facet(ib_facet, "release RPIndexBuffer facet");
    release_facet(vb_facet, "release RPVertexBuffer facet");
    release_facet(vb_manager_facet, "release VertexBufferManager facet");
    require(pipeline->Release() == 0, "release actual RP8 object through its controller");
#ifdef FL_HAS_LSAN
    // Self-test for the suppressions file: FL_LEAK_CANARY=1 leaks a plain project-side
    // allocation; the check below must then report leaks even with the external GPU
    // suppressions active (logs/font-modal/asan-c-canary.log).
    const bool canary_armed = std::getenv("FL_LEAK_CANARY") != nullptr;
    if (canary_armed)
    {
        wchar_t* const canary = static_cast<wchar_t*>(std::malloc(128 * sizeof(wchar_t)));
        canary[0] = L'x';
        std::puts("native font modal: leak canary armed");
    }

    // Symbolized leak report while every DACOM module is still mapped (the end-of-run
    // report shows unloaded modules as <unknown module>).  The CTest environment points
    // LSAN_OPTIONS at tests/lsan-font-modal.supp, which suppresses only the verified
    // external DXVK/Mesa/fontconfig allocations (evidence: logs/font-modal/
    // asan-slowunwind.log); any project-code leak still fails this check.
    std::puts("native font modal: recoverable leak check (external GPU suppressions applied)");
    const int leaked = __lsan_do_recoverable_leak_check();
    require(leaked == 0 || (canary_armed && leaked != 0),
            "no project leaks with modules still mapped");
#endif
    require(manager->Shutdown() == GR_OK, "unregister and unload native module");
    fl_port::unload_module(*dacom);
    DestroyWindow(window);
    SDL_Quit();
    std::filesystem::remove_all(data_root);

    std::puts("native font modal passed: NnError::Create, SubHeader binding, mixed-script "
              "wrap through FontStringWordWrap, real modal pixels on RP8, repeated rebuilds, "
              "empty and single-line texts, font swap, FHudWideText primitives, Win3D teardown");
    return 0;
}
