#include "DALib.h"
#include "common_misc.h"
#include "common_server_types.h"
#include "common_universe.h"
#include "dacom.h"
#include "linux_port/client_startup.h"
#include "linux_port/module_loader.h"
#include "login_mgr.h"
#include "player_spawn.h"
#include "readfile.h"
#include "server_connect.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace
{
    struct TemporaryProfile
    {
        char Path[64] = "/tmp/freelancer-sp.XXXXXX";
        bool Created = false;

        bool Open()
        {
            Created = mkdtemp(Path) != nullptr;
            if (!Created)
                return false;
            for (const char* name : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
                                     "XDG_STATE_HOME", "XDG_CACHE_HOME"})
                if (setenv(name, Path, 1) != 0)
                    return false;
            return true;
        }

        ~TemporaryProfile()
        {
            if (Created)
            {
                std::error_code error;
                fs::remove_all(Path, error);
                if (error)
                    std::fprintf(stderr, "cannot remove temporary profile: %s\n", Path);
            }
        }
    };

    struct EngineSession
    {
        std::optional<fl_port::ModuleHandle> DacomModule;
        bool Started = false;

        ~EngineSession()
        {
            if (Started)
                ShutdownServerConnection();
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
    };

    int Run(const fs::path& modules, const fs::path& data, const fs::path& ini)
    {
        std::error_code error;
        const auto executable = fs::read_symlink("/proc/self/exe", error);
        if (error || executable.native().size() >= sizeof(SStartupInfo::ModulePath) ||
            ini.native().size() >= sizeof(SStartupInfo::IniPath) ||
            !fs::is_directory(data) || !fs::is_regular_file(ini))
        {
            std::fprintf(stderr, "invalid DATA, configuration or module path\n");
            return 2;
        }

        TemporaryProfile profile;
        if (!profile.Open())
        {
            std::perror("isolating the headless profile");
            return 1;
        }
        std::string dataError;
        if (!fl_port::prepare_client_data_override(data.c_str(), dataError))
        {
            std::fprintf(stderr, "%s\n", dataError.c_str());
            return 1;
        }
        fs::current_path(modules);
        EngineSession session;
        session.DacomModule = fl_port::load_module(modules / "libdacom.so");
        if (!session.DacomModule)
        {
            std::fprintf(stderr, "DACOM load failed: %s\n", fl_port::module_loader_last_error().c_str());
            return 1;
        }
        DALib::Dacom = DACOM_Acquire();
        const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
            "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n";
        if (!DALib::Dacom || DALib::Dacom->SetINIConfig(config.c_str(), 2) < 0)
            return 1;
        DALib::OpenData(data.c_str());
        if (!DALib::Data)
            return 1;
        AGGDESC description{sizeof(AGGDESC), "Engine"};
        if (DALib::Dacom->CreateInstance(&description, reinterpret_cast<void**>(&DALib::Engine)) < 0 ||
            !DALib::Engine || DALib::Engine->SetFilesystem(DALib::Data) != GR_OK)
            return 1;

        // Startup can report success for an unreadable INI. Check through
        // the same reader before calling the client entry point.
        INI_Reader reader;
        if (!reader.open(ini.c_str(), false))
        {
            std::fprintf(stderr, "configuration cannot be opened\n");
            return 1;
        }
        reader.close();
        SetMultiPlayer(false);
        std::strcpy(G_LocalServerDll, "rpclocal.dll");
        session.Started = StartServer(ini.c_str());
        if (!session.Started)
        {
            std::fprintf(stderr, "local server startup failed\n");
            return 1;
        }

        const auto systems = Universe::num_systems();
        const auto bases = Universe::num_bases();
        std::printf("world systems=%u bases=%u\n", systems, bases);
        if (!systems || !bases)
            return 1;
        for (auto* system = Universe::GetFirstSystem(); system; system = Universe::GetNextSystem())
            std::printf("system %08x %s\n", system->GetId(), system->GetNickname());
        for (auto* base = Universe::GetFirstBase(); base; base = Universe::GetNextBase())
            std::printf("base %08x %s\n", base->GetId(), base->GetNickname());

        const auto connected = G_LoginMgr.Connect(true);
        const auto player = GetPlayerConnectionId();
        std::printf("connect result=%d session=%u\n", connected, player);
        if (connected != 1 || player == 0)
            return 1;
        G_LoginMgr.bCreateAccount = 0;
        const auto missing = G_LoginMgr.Login();
        std::printf("login result=%d response=%u\n", missing, unsigned(G_LoginMgr.LoginStatus));
        if (missing != 0 || !G_LoginMgr.bLoginResponse || G_LoginMgr.LoginStatus != 2)
            return 1;
        G_LoginMgr.bCreateAccount = 1;
        const auto accepted = G_LoginMgr.Login();
        const auto loginStatus = G_LoginMgr.LoginStatus;
        const bool received = G_LoginMgr.bLoginResponse;
        std::printf("login-create result=%d response=%u\n", accepted, unsigned(loginStatus));
        ShutdownServerConnection();
        session.Started = false;
        const bool disconnected = !GetLocalServerInterface() && !GetPlayerConnectionId();
        std::printf("shutdown disconnected=%d\n", disconnected);
        return accepted == 1 && received && loginStatus == 3 && disconnected ? 0 : 1;
    }
}

int main(int argc, char** argv)
{
    if (argc != 4)
    {
        std::fprintf(stderr, "usage: %s MODULE_DIRECTORY DATA_DIRECTORY FREELANCER_INI\n", argv[0]);
        return 2;
    }
    try
    {
        return Run(fs::absolute(argv[1]), fs::absolute(argv[2]), fs::absolute(argv[3]));
    }
    catch (const fs::filesystem_error& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
