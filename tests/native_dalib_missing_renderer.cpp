// Missing optional loader dependencies must not reach dependent render consumers.
#include "DALib.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

static void require(bool ok, const char* message)
{
    if (!ok) { std::fprintf(stderr, "missing renderer: %s\n", message); std::exit(1); }
}

int main(int argc, char** argv)
{
    require(argc == 3, "module directory and scenario");
    const bool headless = std::string(argv[2]) == "headless";
    require(headless || std::string(argv[2]) == "missing", "known scenario");
    std::filesystem::current_path(std::filesystem::absolute(argv[1]));
    std::ifstream input("DACOM.INI");
    std::string config{std::istreambuf_iterator<char>(input), {}};
    const auto renderer = config.find("\nRP8.dll\n");
    require(renderer != std::string::npos, "actual configuration includes RP8 library");
    config.insert(renderer + 1, ";"); // Keep [System] DirectX8 and its actual dependants.
    if (headless)
        config = std::string("[DACOM]\nIgnoreDACOMEnv=true\nDllPath=") +
            std::filesystem::current_path().string() + "\n[Libraries]\n"
            "ReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n"
            "[System]\n[Engine]\nAnimation\nHardpoint\n";
    char directory[] = "/tmp/fl-missing-renderer-XXXXXX";
    require(mkdtemp(directory), "private configuration directory");
    const auto ini = std::filesystem::path(directory) / "DACOM.INI";
    { std::ofstream output(ini); output << config; require(bool(output), "fixture configuration"); }
    require(SDL_Init(SDL_INIT_VIDEO), "SDL video initialization");
    auto* window = SDL_CreateWindow("missing renderer fixture", 64, 64, SDL_WINDOW_HIDDEN);
    require(window, "actual host window");
    std::fprintf(stderr, "fixture: entering DALib startup\n");
    const bool started = DALib::Startup(reinterpret_cast<HWND>(window), ini.c_str());
    require(started == headless, "only an unconfigured renderer may be absent");
    if (headless)
        require(DALib::Dacom && DALib::Engine && !DALib::Pipeline,
            "actual headless engine remains available without a configured renderer");
    else
        require(!DALib::Dacom && !DALib::Pipeline && !DALib::Engine && !DALib::Sound,
            "failed startup leaves no acquired subsystem globals");
    std::fprintf(stderr, "fixture: entering DALib shutdown\n");
    DALib::Shutdown(reinterpret_cast<HWND>(window));
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::filesystem::remove_all(directory);
    std::puts(headless ? "unconfigured renderer remains optional for headless startup"
                       : "missing configured renderer exits before dependent consumers");
}
