#include "dacom.h"
#include "luaprofile.h"
#include "readfile.h"
#include "thorn_iface.h"
#include "linux_port/module_loader.h"
#include "msvcrt_numeric_format.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>
#include <unistd.h>

static int checks;
static void require(bool condition,const char* message)
{
    ++checks;
    if (!condition) { std::fprintf(stderr,"native scripts: %s\n",message); std::abort(); }
}
int main(int argc,char** argv)
{
    require(argc == 2,"module directory");
    const std::filesystem::path directory(argv[1]);
    auto dacom = fl_port::load_module(directory/"libdacom.so");
    require(bool(dacom),"actual DACOM load");
    auto* manager = DACOM_Acquire();
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + directory.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nluaprofile.dll\nThorn.dll\n";
    require(manager->SetINIConfig(config.c_str(),2) == GR_OK,"actual script module initialization");
    char temporary[] = "/tmp/fl-lua-XXXXXX";
    require(mkdtemp(temporary),"fixture directory");
    const auto scene_path = std::filesystem::path(temporary) / "default-camera.thn";
    {
        std::ofstream scene(scene_path);
        scene << "duration = 1\n"
              << "entities = { camera = { type = CAMERA }, monitor = { type = MONITOR } }\n"
              << "events = { { 0.25, START_IK, { 'monitor', 'camera' },"
                 " { end_effector = 'HpHand', target_part = 'HpTarget',"
                 " count_to_root = 2, ik_id = 7, pcurve_period = 13 } },\n"
                 " { 0.5, START_AUDIO_PROP_ANIM, { 'monitor', 'camera' },"
                 " { audioprops = { ain = 123, aout = 321 } } } }\n";
    }
    FFileSystemDesc file{};
    file.Size = kFileSystemDescExtendedSize;
    file.ComponentName = "FileSystem";
    file.Implementation = "DOS";
    file.Path = scene_path.c_str();
    file.Access = GENERIC_READ;
    file.ShareMode = FILE_SHARE_READ;
    file.Creation = OPEN_EXISTING;
    file.Flags = 0x08000080;
    file.Field30 = 0xffffffffu;
    IFileSystem* filesystem = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&file),
                reinterpret_cast<void**>(&filesystem)) == GR_OK && filesystem,
            "open scene through ReadFile");
    FAGGDESC14 script_desc{sizeof(FAGGDESC14), "IScriptEngine", nullptr, nullptr, 0};
    IScriptEngine* engine = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&script_desc),
                reinterpret_cast<void**>(&engine)) == GR_OK && engine, "real Thorn engine");
    require(engine->Slot4Load(filesystem) == GR_OK && engine->Slot14EventCount() == 3,
            "scene has the scripted IK, audio and default camera events");
    const auto* event = static_cast<const FThornEventDesc*>(engine->Slot15EventByIndex(0));
    require(event && event->Type == kThornTypeSetCamera && event->StartMs == 0 && event->ParamCurve == nullptr &&
                event->Field28 == 0, "default camera event uses a complete native descriptor");
    const auto* monitor = static_cast<const FThornEntitySnap*>(engine->Slot9Entity(event->PrimaryIndex));
    const auto* camera = static_cast<const FThornEntitySnap*>(engine->Slot9Entity(event->SecondaryIndex));
    require(monitor && monitor->Type == kThornEntityMonitor &&
                camera && camera->Type == kThornEntityCamera, "default event connects monitor to camera");
    const auto* ik = static_cast<const FThornStartIkDesc*>(engine->Slot15EventByIndex(1));
    require(ik && ik->Common.Type == kThornTypeStartIk && ik->Common.StartMs == 250 &&
                ik->Common.Field28 == 13 && ik->CountToRoot == 2 &&
                ik->Key && ik->Key != reinterpret_cast<void*>(7),
            "IK event publishes its native common fields and event key");
    require(ik->EndEffector && std::strcmp(ik->EndEffector, "HpHand") == 0 &&
                ik->TargetPart && std::strcmp(ik->TargetPart, "HpTarget") == 0,
            "IK event owns both name strings after parsing");
    filesystem->Release();

    char saved[4096]{};
    FFileSystemDesc output{};
    output.Size = kFileSystemDescMemorySize;
    output.ComponentName = "FileSystem";
    output.Implementation = "MEM";
    output.Access = GENERIC_WRITE;
    output.Creation = CREATE_ALWAYS;
    output.MemBuffer = saved;
    output.MemSize = sizeof(saved);
    output.MemFlags = 1;
    filesystem = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&output),
                reinterpret_cast<void**>(&filesystem)) == GR_OK && filesystem,
            "open scene output through ReadFile");
    require(engine->Slot5Save(filesystem) == GR_OK, "save the audio animation event");
    filesystem->Release();
    engine->Release();
    require(std::string_view(saved, sizeof(saved)).find("audioprops = {ain = 123, aout = 321}") !=
                std::string_view::npos,
            "audio animation saves integer cone angles");

    ILua* objects[2]{};
    for (int i=0;i<2;++i) {
        FAGGDESC14 desc{sizeof(FAGGDESC14),"ILua",nullptr,nullptr,0};
        require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&desc),reinterpret_cast<void**>(&objects[i])) == GR_OK && objects[i],"real Lua factory");
        const auto file = std::filesystem::path(temporary)/(i ? "second.lua" : "first.lua");
        { std::ofstream source(file);
          source << "Settings = { label = '" << (i ? "second" : "first") << "', answer = 42 }\n"
                 << "function echo(x) return x end\nfunction calc(x) return (x * 3 + 1) / 2 end\n"; }
        IProfileParser* parser = nullptr;
        require(objects[i]->QueryInterface("IProfileParser",reinterpret_cast<void**>(&parser)) == GR_OK && parser,"real parser facet");
        require(parser->LoadFile(file.c_str(),0) == GR_OK,"execute actual Lua text parser");
        void* section = parser->OpenSection("Settings",3);
        require(section,"actual Lua table section");
        char value[64]{};
        require(parser->GetString(section,"label",value,sizeof(value)) > 0 &&
                std::strcmp(value,i ? "second" : "first") == 0,"independent VM globals");
        require(parser->GetString(section,"answer",value,sizeof(value)) > 0 &&
                std::strcmp(value,"42") == 0,"actual VM numeric to string");
        require(parser->CloseSection(section) == 1,"section reference release");
        parser->Release();
    }
    char digits[32]; int point = 0, sign = 0;
    require(_ecvt_s(digits,sizeof(digits),0.125,17,&point,&sign) == 0 &&
            std::strcmp(digits,"12500000000000000") == 0 && point == 0 && sign == 0,
            "actual reentrant decimal conversion");
    char tiny[2] = {'x','x'};
    require(_ecvt_s(tiny,sizeof(tiny),0.125,17,&point,&sign) == ERANGE && tiny[0] == 0,
            "decimal conversion reports insufficient buffer");
    {
        FLuaTaggedValue input{},output{}; input.Tag = 6; input.Payload.Number = 4;
        FLuaTaggedValue* arguments[] = {&input};
        require(objects[1]->InvokeGlobal("calc",&output,1,arguments) == GR_OK &&
                output.Tag == 9 && output.Payload.String && std::strcmp(output.Payload.String,"6.5") == 0,
                "actual parsed VM arithmetic");
        std::free(output.Payload.String);
    }
    const double values[] = {0.,-0.,1.25,1e20,1e-5,std::numeric_limits<double>::infinity()};
    const char* expected[] = {"0","-0","1.25","1e+020","1e-005","1.#INF"};
    for (unsigned i=0;i<6;++i) {
        FLuaTaggedValue input{},output{}; input.Tag = 6; input.Payload.Number = values[i];
        FLuaTaggedValue* arguments[] = {&input};
        require(objects[0]->InvokeGlobal("echo",&output,1,arguments) == GR_OK,"actual VM callback");
        require(output.Tag == 9 && output.Payload.String && std::strcmp(output.Payload.String,expected[i]) == 0,"golden Lua number text");
        std::free(output.Payload.String);
    }
    // Loading/using a second embedded runtime must not replace the first VM's
    // globals. Thorn and luaprofile have independent hidden C symbols.
    FAGGDESC14 desc{sizeof(FAGGDESC14),"LinearPCurve",nullptr,nullptr,0};
    IParamCurve* curve = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&desc),reinterpret_cast<void**>(&curve)) == GR_OK && curve,"real Thorn curve factory");
    require(curve->GetKeyCount() == 2 && curve->Evaluate(0.5f) == 0.5f,"real default linear curve midpoint");
    curve->Release();
    for (auto* object:objects) object->Release();
    std::filesystem::remove_all(temporary);
    require(manager->Shutdown() == GR_OK,"script factory shutdown");
    fl_port::unload_module(*dacom);
    std::printf("native scripts: %d checks passed\n",checks);
}
