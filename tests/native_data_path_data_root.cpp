#include "DALib.h"
#include "RP8.h"
#include "dacom.h"
#include "dacom_iids.h"
#include "globals.h"
#include "linux_port/module_loader.h"
#include "linux_port/path_util.h"
#include "nn_preferences.h"
#include "render/IRenderPipeline.h"
#include "server_playerdb.h"
#include "perf_options.h"
#include <unistd.h>
#include <cmath>
#include <iterator>

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>

extern char g_InitialWorldPath[260];

namespace
{
void Require(bool Condition, const char* Message)
{
    if (!Condition)
    {
        std::fprintf(stderr, "native data path test: %s\n", Message);
        std::fflush(stderr);
        std::abort();
    }
}

void WriteFile(const std::filesystem::path& Path, const std::string& Contents)
{
    std::filesystem::create_directories(Path.parent_path());
    std::ofstream File(Path, std::ios::binary);
    File << Contents;
}

void SetDataRoot(const std::filesystem::path& DataRoot)
{
    const std::string Root = DataRoot.string();
    std::snprintf(g_display.data_path.Text, sizeof(g_display.data_path.Text), "%s", Root.c_str());
    g_display.data_path.Text[sizeof(g_display.data_path.Text) - 1] = '\0';
    g_display.data_path.Length = static_cast<unsigned>(std::strlen(g_display.data_path.Text));
}

int RunSeedChild(const std::filesystem::path& Cwd, const std::filesystem::path& DataRoot,
                 const std::filesystem::path& ModuleDir)
{
    std::filesystem::current_path(Cwd);
    SetDataRoot(DataRoot);

    CoInitialize(nullptr);
    auto dacom = fl_port::load_module(ModuleDir / "libdacom.so");
    Require(bool(dacom), "load actual DACOM");
    auto* manager = DACOM_Acquire();
    Require(manager != nullptr, "actual component manager");

    const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + ModuleDir.string() +
                               "\n[Libraries]\nReadFile.dll\nx86math.dll\nRP8.dll\n"
                               "[NativeRP8Acceptance]\nFPU_PRESERVE=1\nLOCKABLE_BACKBUFFER=1\n";
    Require(manager->SetINIConfig(config.c_str(), 2) == GR_OK,
            "load actual RP8 with strict native dependency closure");

    FRp8AggDesc descriptor{sizeof(FRp8AggDesc), kRp8ComponentName, nullptr, nullptr,
                           "NativeRP8Acceptance"};
    IRenderPipeline* pipeline = nullptr;
    Require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&descriptor),
                                    reinterpret_cast<void**>(&pipeline)) == GR_OK &&
                pipeline,
            "create actual native RP8 object");

    IAggregateComponent* aggregate = nullptr;
    Require(pipeline->QueryInterface(Iids::AggregateComponent,
                                     reinterpret_cast<void**>(&aggregate)) == GR_OK && aggregate,
            "actual RP8 aggregate facet");
    Require(aggregate->Initialize() == GR_OK, "actual RP8 property/math initialization");
    aggregate->Release();

    IDAComponent* pipe_component = nullptr;
    Require(pipeline->QueryInterface(Iids::RenderPipeline8B,
                                     reinterpret_cast<void**>(&pipe_component)) == GR_OK &&
                pipe_component,
            "query actual RP8 pipeline facet");
    DALib::Pipeline = static_cast<IRenderPipeline*>(pipe_component);

    FPerfOption* marker = FindPerfOptionByIds(0x578);
    Require(marker != nullptr, "real enable_tooltips option registered");
    marker->Value = -7.0f;
    Require(!NnPreferences::SeedGraphicsDefaults(), "missing optlist reports seed failure");
    Require(marker->Value == -7.0f && marker->Applied == -1.0f,
            "missing optlist does not assign or apply the option");
    // A BINI [Interface] section with one option and five integer parameters.
    const char optlist[] =
        "BINI\x01\0\0\0\x2c\0\0\0"
        "\0\0\x01\0"
        "\x0a\0\x05"
        "\x01\x78\x05\0\0"  // option ID 1400
        "\x01\0\0\0\0"
        "\x01\x25\0\0\0"  // default 37%
        "\x01\x01\0\0\0"
        "\x01\0\0\0\0"
        "Interface\0option\0";
    WriteFile(DataRoot / "INTERFACE/optlist.ini", {optlist, sizeof(optlist) - 1});
    // A new process starts with an empty case resolution cache.
    fl_port::clear_path_resolve_cache();
    const bool SeedOk = NnPreferences::SeedGraphicsDefaults();
    Require(SeedOk, "SeedGraphicsDefaults reports success after configured DATA routing");
    Require(std::fabs(marker->Value - 0.37f) < 0.00001f,
            "restored BINI optlist content applied to the real option registry");

    const auto profile = DataRoot.parent_path() / "profile";
    const auto configHome = profile / "config";
    const auto stateHome = profile / "state";
    Require(setenv("XDG_CONFIG_HOME", configHome.c_str(), 1) == 0, "set XDG config");
    Require(setenv("XDG_STATE_HOME", stateHome.c_str(), 1) == 0, "set XDG state");
    const auto configFile = configHome / "freelancer/PerfOptions.ini";
    const auto stateFile = stateHome / "freelancer/PerfOptions.ini";
    const std::string oldSettings = "[Display]\nsize = 640, 480\n";
    WriteFile(stateFile, oldSettings);
    FPerfDisplaySettings display{};
    Require(!LoadPerfOptions("PerfOptions.ini", &display) && display.Width == 0,
            "an old state-directory file does not supply display settings");
    SavePerfOptions("PerfOptions.ini");
    Require(std::filesystem::is_regular_file(configFile), "save to the XDG config directory");
    std::ifstream oldFile(stateFile);
    const std::string oldContents((std::istreambuf_iterator<char>(oldFile)), {});
    Require(oldContents == oldSettings, "saving settings leaves the state directory alone");
    WriteFile(configFile, "[PerfVersion]\nversion = 5\n[PerfCount]\ncount = 0\n"
                          "[Display]\nsize = 1024, 768\n");
    Require(LoadPerfOptions("PerfOptions.ini", &display) && display.Width == 1024 &&
                display.Height == 768,
            "load the display settings from the XDG config directory");

    pipe_component->Release();
    DALib::Pipeline = nullptr;
    Require(pipeline->Release() == 0, "release actual RP8 object through its controller");
    Require(manager->Shutdown() == GR_OK, "unregister and unload native module");
    fl_port::unload_module(*dacom);
    CoUninitialize();
    return 0;
}

int RunServerChild(const std::filesystem::path& Cwd, const std::filesystem::path& DataRoot,
                   const std::filesystem::path& ModuleDir)
{
    std::filesystem::current_path(Cwd);

    CoInitialize(nullptr);
    auto dacom = fl_port::load_module(ModuleDir / "libdacom.so");
    Require(bool(dacom), "load actual DACOM");
    auto* manager = DACOM_Acquire();
    Require(manager != nullptr, "actual component manager");

    const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + ModuleDir.string() +
                               "\n[Libraries]\nReadFile.dll\nx86math.dll\n";
    Require(manager->SetINIConfig(config.c_str(), 2) == GR_OK,
            "load actual ReadFile dependency closure");

    DALib::Dacom = static_cast<ICOManager*>(manager);
    DALib::OpenData(DataRoot.c_str());
    Require(DALib::Data != nullptr, "actual ReadFile data file system");

    std::snprintf(g_InitialWorldPath, sizeof(g_InitialWorldPath), "world/solarwrld.ini");
    g_InitialWorldPath[sizeof(g_InitialWorldPath) - 1] = '\0';

    const std::filesystem::path Account = DataRoot / "accounts/character";
    std::filesystem::create_directories(Account);

    const bool RestartOk = Players.create_restart_file(Account.c_str());
    Require(RestartOk, "restart-world raw fopen resolved through the configured DATA root");

    std::ifstream file(Account / "Restart.fl", std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(file)), {});
    Require(bytes.size() > 4 && bytes.substr(0, 4) == "FLS1",
            "restart has an encoded save header");
    const std::string published = bytes;
    std::snprintf(g_InitialWorldPath, sizeof(g_InitialWorldPath), "world/missing.ini");
    Require(!Players.create_restart_file(Account.c_str()),
            "missing restart world reports failure");
    std::ifstream retained(Account / "Restart.fl", std::ios::binary);
    const std::string after((std::istreambuf_iterator<char>(retained)), {});
    Require(after == published, "failed restart creation preserves the previous file");
    // Independent FLS1 decoding: the documented key is the four bytes of Gene.
    const unsigned char key[] = {0x47, 0x65, 0x6e, 0x65};
    for (size_t i = 4; i < bytes.size(); ++i)
        bytes[i] ^= static_cast<unsigned char>((key[(i - 4) % 4] + (i - 4)) | 0x80);
    Require(bytes.find("[native_world]\nmarker = external-world-73\n") != std::string::npos,
            "restart contains the case-resolved external world content");
    Require(bytes.find("[native_template]\nmarker = external-template-19\n") != std::string::npos,
            "restart contains the case-resolved template next to DATA");

    DALib::CloseData();
    Require(DALib::Data == nullptr, "CloseData drops the ReadFile data file system");
    DALib::Dacom = nullptr;
    Require(manager->Shutdown() == GR_OK, "unregister and unload native module");
    fl_port::unload_module(*dacom);
    CoUninitialize();
    return 0;
}

}

int main(int argc, char** argv)
{
    Require(argc == 3, "mode and module directory arguments");
    const auto modules = std::filesystem::absolute(argv[2]);
    const auto old_cwd = std::filesystem::current_path();
    char pattern[] = "/tmp/fl-data-path-XXXXXX";
    Require(mkdtemp(pattern) != nullptr, "unique fixture directory");
    const std::filesystem::path root(pattern);
    const auto cwd = root / "runtime's folder/bin";
    const auto data = root / "external data/DATA";
    std::filesystem::create_directories(cwd);
    WriteFile(data.parent_path() / "eXe/newplayer.fl",
              "[native_template]\nmarker = external-template-19\n");
    WriteFile(data / "WORLD/SOLARWRLD.INI",
              "[native_world]\nmarker = external-world-73\n");
    int result = 1;
    if (std::strcmp(argv[1], "preferences") == 0)
        result = RunSeedChild(cwd, data, modules);
    else if (std::strcmp(argv[1], "server") == 0)
        result = RunServerChild(cwd, data, modules);
    std::filesystem::current_path(old_cwd);
    std::filesystem::remove_all(root);
    return result;
}
