#include "DALib.h"
#include "common_net.h"
#include "common_server_types.h"
#include "common_timing.h"
#include "dacom.h"
#include "linux_port/module_loader.h"
#include "portable_utf16.h"
#include "readfile.h"
#include "remoteclient.h"
#include "server_iserverimpl.h"

#include <charconv>
#include <chrono>
#include <codecvt>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <locale>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace fs = std::filesystem;

namespace
{
    volatile std::sig_atomic_t StopRequested = 0;

    void RequestStop(int)
    {
        StopRequested = 1;
    }

    bool InstallSignalHandlers()
    {
        struct sigaction action{};
        action.sa_handler = RequestStop;
        sigemptyset(&action.sa_mask);
        return sigaction(SIGINT, &action, nullptr) == 0 &&
               sigaction(SIGTERM, &action, nullptr) == 0;
    }

    struct Options
    {
        fs::path Data;
        fs::path Ini;
        unsigned Port = 14041;
        unsigned MaxPlayers = 16;
        std::wstring Name = L"Freelancer Server";
        std::wstring Description;
        std::wstring Password;
        bool AllowPvp = false;
        bool AllowNewPlayers = true;
    };

    void Usage(FILE* stream)
    {
        std::fputs("Usage: flserverd --data DIRECTORY [--ini FILE] [--port PORT]\n"
                   "                 [--name NAME] [--description TEXT] [--password PASSWORD]\n"
                   "                 [--players COUNT] [--allow-pvp] [--no-new-players]\n",
                   stream);
    }

    unsigned ParseNumber(std::string_view value, unsigned min, unsigned max)
    {
        unsigned result = 0;
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, result);
        if (parsed.ec != std::errc{} || parsed.ptr != end || result < min || result > max)
            throw std::invalid_argument("expected a number from " + std::to_string(min) +
                                        " to " + std::to_string(max));
        return result;
    }

    std::wstring ParseText(const char* value, std::size_t maxUnits) try
    {
        std::wstring_convert<std::codecvt_utf8<wchar_t>> conversion;
        const auto text = conversion.from_bytes(value);
        if (PortableUtf16::Encode(text).size() > maxUnits)
            throw std::invalid_argument("text exceeds the server's " + std::to_string(maxUnits) +
                                        " UTF-16 code unit limit");
        return text;
    }
    catch (const std::range_error&)
    {
        throw std::invalid_argument("expected UTF-8 text");
    }

    Options ParseArgs(int argc, char** argv)
    {
        Options options;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view option(argv[i]);
            if (option == "--allow-pvp")
            {
                options.AllowPvp = true;
                continue;
            }
            if (option == "--no-new-players")
            {
                options.AllowNewPlayers = false;
                continue;
            }

            if (option != "--data" && option != "--ini" && option != "--port" &&
                option != "--name" && option != "--description" && option != "--password" &&
                option != "--players")
                throw std::invalid_argument("unknown option " + std::string(option));
            if (++i == argc)
                throw std::invalid_argument("missing value for " + std::string(option));

            try
            {
                if (option == "--data") options.Data = argv[i];
                else if (option == "--ini") options.Ini = argv[i];
                else if (option == "--port") options.Port = ParseNumber(argv[i], 1, 65535);
                else if (option == "--players") options.MaxPlayers = ParseNumber(argv[i], 1, 128);
                else if (option == "--name") options.Name = ParseText(argv[i], 32);
                else if (option == "--description") options.Description = ParseText(argv[i], 128);
                else if (option == "--password") options.Password = ParseText(argv[i], 16);
            }
            catch (const std::logic_error& error)
            {
                throw std::invalid_argument(std::string(option) + " " + error.what());
            }
        }
        if (options.Data.empty())
            throw std::invalid_argument("--data DIRECTORY is required");
        if (options.Name.empty())
            throw std::invalid_argument("--name cannot be empty");
        return options;
    }

    struct HostSession
    {
        std::optional<fl_port::ModuleHandle> DacomModule;
        bool Running = false;

        ~HostSession()
        {
            if (Running)
                Server.Shutdown();
            if (DALib::Engine)
            {
                DALib::Engine->Release();
                DALib::Engine = nullptr;
            }
            DALib::CloseData();
            if (DALib::Dacom)
            {
                DALib::Dacom->Shutdown();
                DALib::Dacom = nullptr;
            }
            if (DacomModule)
                fl_port::unload_module(*DacomModule);
        }

        bool Open(const fs::path& modules, const fs::path& data)
        {
            DacomModule = fl_port::load_module(modules / "libdacom.so");
            if (!DacomModule)
            {
                std::fprintf(stderr, "DACOM load failed: %s\n", fl_port::module_loader_last_error().c_str());
                return false;
            }

            // Only the file, math and engine components are needed to host a world.
            const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
                "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n";
            DALib::Dacom = DACOM_Acquire();
            if (!DALib::Dacom || DALib::Dacom->SetINIConfig(config.c_str(), 2) != GR_OK)
            {
                std::fputs("DACOM headless initialization failed\n", stderr);
                return false;
            }
            DALib::OpenData(data.c_str());
            if (!DALib::Data)
            {
                std::fputs("Cannot open the DATA directory\n", stderr);
                return false;
            }

            AGGDESC description{sizeof(AGGDESC), "Engine"};
            if (DALib::Dacom->CreateInstance(&description, reinterpret_cast<void**>(&DALib::Engine)) != GR_OK ||
                !DALib::Engine || DALib::Engine->SetFilesystem(DALib::Data) != GR_OK)
            {
                std::fputs("Headless engine initialization failed\n", stderr);
                return false;
            }
            return true;
        }
    };

    void RunSimulation()
    {
        using Clock = std::chrono::steady_clock;
        constexpr auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / 30));
        auto last = Clock::now();

        while (!StopRequested)
        {
            std::this_thread::sleep_until(last + period);
            if (StopRequested)
                break;
            const auto now = Clock::now();
            const double delta = std::chrono::duration<double>(now - last).count();
            last = now;
            Timing::read();
            Server.Update();
            Timing::UpdateGlobalTime(delta);
            Server.ElapseTime(static_cast<float>(delta));
        }
    }

    int Run(const Options& options)
    {
        const auto executable = fs::read_symlink("/proc/self/exe");
        const auto modules = executable.parent_path();
        const auto data = fs::canonical(options.Data);
        const auto ini = options.Ini.empty() ? modules / "freelancer.ini" : fs::absolute(options.Ini);
        SStartupInfo startup{};
        if (!fs::is_directory(data) || data.native().size() >= 0x104 || !fs::is_regular_file(ini) ||
            ini.native().size() >= sizeof(startup.IniPath))
        {
            std::fputs("Invalid DATA directory or freelancer.ini path\n", stderr);
            return 2;
        }
        if (setenv("FREELANCER_DATA", data.c_str(), 1) != 0 || !InstallSignalHandlers())
        {
            std::perror("Cannot initialize the dedicated host");
            return 1;
        }

        fs::current_path(modules);
        HostSession session;
        if (!session.Open(modules, data))
            return 1;

        SetIsMPServer(true);
        std::strcpy(startup.ModulePath, "libRemoteClient.so");
        std::strcpy(startup.IniPath, ini.c_str());
        startup.MaxPlayers = options.MaxPlayers;
        startup.Port = options.Port;
        startup.bAllowPvp = options.AllowPvp;
        startup.bAllowNewPlayers = options.AllowNewPlayers;
        session.Running = Server.Startup(startup);
        if (!session.Running)
        {
            std::fprintf(stderr, "Dedicated server could not start on UDP port %u\n", options.Port);
            return 1;
        }

        SetRemoteClientSessionName(options.Name.c_str());
        SetRemoteClientPassword(options.Password.c_str());
        unsigned major, minor, build;
        if (DACOM_GetDllVersion(executable.c_str(), &major, &minor, &build) != 0)
        {
            major = 1;
            minor = 0;
            build = 11;
        }
        const auto version = (major << 24) | ((minor & 0xffu) << 16) | (build & 0xffffu);
        SetRemoteClientResponseData(options.AllowPvp, options.AllowNewPlayers, static_cast<int>(version),
                                    options.Description.c_str(), Server.GetServerID(), Server.GetServerSig());
        std::printf("Dedicated server listening on UDP port %u (maximum %u players)\n",
                    options.Port, options.MaxPlayers);
        std::fflush(stdout);
        RunSimulation();
        std::puts("Stopping dedicated server");
        return 0;
    }
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--help")
    {
        Usage(stdout);
        return 0;
    }
    try
    {
        return Run(ParseArgs(argc, argv));
    }
    catch (const std::invalid_argument& error)
    {
        std::fprintf(stderr, "flserverd: %s\n", error.what());
        return 2;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "flserverd: %s\n", error.what());
        return 1;
    }
}
