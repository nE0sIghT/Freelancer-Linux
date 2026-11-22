#include "DALib.h"
#include "dacom.h"
#include "readfile.h"
#include "common_dataconfig.h"
#include "common_universe.h"
#include "common_ini.h"
#include "common_newchar.h"
#include "linux_port/module_loader.h"
#include <cstdio>
#include <filesystem>
#include <string>

// Headless data initialization through the real Common implementation. This
// diagnostic does not create a substitute client or claim a playable server.
struct Progress final : DataConfig::ProgressCB
{
    int Slot00(const char* value) override
    {
        std::printf("data: %s\n",value); std::fflush(stdout); return 0;
    }
};
int main(int argc, char** argv)
{
    if (argc != 4) {
        std::fprintf(stderr,"usage: %s MODULE_DIRECTORY DATA_DIRECTORY FREELANCER_INI\n",argv[0]);
        return 2;
    }
    const auto modules = std::filesystem::absolute(argv[1]);
    const auto data = std::filesystem::absolute(argv[2]);
    const auto ini = std::filesystem::absolute(argv[3]);
    if (!std::filesystem::is_directory(data) || !std::filesystem::is_regular_file(ini)) {
        std::fprintf(stderr,"DATA directory or configuration missing\n"); return 2;
    }
    auto dacom = fl_port::load_module(modules/"libdacom.so");
    if (!dacom) { std::fprintf(stderr,"DACOM load failed\n"); return 1; }
    auto* manager = DACOM_Acquire();
    if (!manager) return 1;
    const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n";
    if (manager->SetINIConfig(config.c_str(),2) < 0) return 1;
    DALib::Dacom = manager;
    DALib::OpenData(data.c_str());
    if (!DALib::Data) return 1;
    AGGDESC engineDescription{sizeof(AGGDESC), "Engine"};
    if (manager->CreateInstance(&engineDescription,reinterpret_cast<void**>(&DALib::Engine)) < 0 ||
        !DALib::Engine) { std::fprintf(stderr,"actual Engine creation failed\n"); return 1; }
    DALib::Engine->SetFilesystem(DALib::Data);
    // startup returns zero even if its configuration failed to open in retail;
    // validate it explicitly so this diagnostic cannot report that as success.
    INI_Reader reader;
    if (!reader.open(ini.c_str(),false)) {
        std::fprintf(stderr,"configuration cannot be opened\n"); return 1;
    }
    reader.close();
    Progress progress;
    const int status = DataConfig::startup(ini.c_str(),nullptr,&progress);
    const unsigned systems = Universe::num_systems(), bases = Universe::num_bases();
    const int graph = pub::StateGraph::get_state_graph("NOTHING",pub::StateGraph::LEADER);
    std::printf("Common data startup=%d systems=%u bases=%u state_graph=%d\n",status,systems,bases,graph);
    std::fflush(stdout);
    DataConfig::shutdown();
    DALib::Engine->Release(); DALib::Engine = nullptr;
    DALib::CloseData(); DALib::Dacom = nullptr;
    manager->Shutdown(); fl_port::unload_module(*dacom);
    return status == 0 && systems && bases && graph >= 0 ? 0 : 1;
}
