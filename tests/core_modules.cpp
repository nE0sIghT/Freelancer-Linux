#include "dacom.h"
#include "readfile.h"
#include "linux_port/path_util.h"
#include "x86math.h"
#include "engine/engbase.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

extern "C" int FL_ModuleInitialize(void*);
extern "C" void FL_ModuleShutdown();

static void require(bool condition, const char* message)
{
    if (!condition) { std::fprintf(stderr, "core modules: %s\n", message); std::abort(); }
}

static int __cdecl count_factory(IDAComponent*, const char*, void*, void* context)
{
    ++*static_cast<int*>(context);
    return 1;
}

static void check_factory_priority(ICOManager* manager)
{
    IDAComponent* factory = nullptr;
    const auto firstFactory = [](IDAComponent* entry, const char*, void*, void* context) {
        *static_cast<IDAComponent**>(context) = entry;
        return 0;
    };
    require(manager->EnumerateComponents("3DMathEngine", firstFactory, &factory) == GR_OK &&
            factory, "find registered factory");
    const char* name = "TestFactoryPriority";
    require(manager->RegisterComponent(factory, name, reinterpret_cast<void*>(std::intptr_t{-1}))
                == GR_OK, "register maximum DWORD priority");
    std::uintptr_t priority = 0;
    const auto readPriority = [](IDAComponent*, const char*, void* value, void* context) {
        *static_cast<std::uintptr_t*>(context) = reinterpret_cast<std::uintptr_t>(value);
        return 0;
    };
    require(manager->EnumerateComponents(name, readPriority, &priority) == GR_OK &&
            priority == UINT32_MAX, "factory priority is one unsigned DWORD");
    require(manager->UnregisterComponent(factory, name) == GR_OK, "unregister priority fixture");
}

static void check_channel_binding(IChannel* channel)
{
    struct Owner final : IChannelOwner
    {
        int DACOM_API Apply(float*, unsigned long, const FAnimBindOut*, float) override { return 0; }
    } owner;
    int sink{}, context{}, target{};
    FAnimBindOut input{2, &sink, &context, reinterpret_cast<FEngineInstance*>(&target)};
    constexpr auto padding_start = sizeof(input.Kind);
    constexpr auto padding_size = offsetof(FAnimBindOut, Extra) - padding_start;
    std::memset(reinterpret_cast<unsigned char*>(&input) + padding_start, 0xa5, padding_size);
    const unsigned long key = channel->CreateTyped(&owner, 4, &input, nullptr);
    require(key != 0 && key != 0xffffffffUL, "create typed animation channel");
    FAnimBindOut output{};
    auto* padding = reinterpret_cast<unsigned char*>(&output) + padding_start;
    std::memset(padding, 0x5a, padding_size);
    require(channel->GetHeader(&output, key) == &output && output.Kind == 2 &&
            output.Extra == input.Extra && output.Typed == input.Typed &&
            output.Instance == input.Instance, "channel binding preserves all three pointers");
    for (std::size_t i = 0; i < padding_size; ++i)
        require(padding[i] == 0x5a, "channel binding writes a single kind word");
    require(channel->SetUser(key, 0x3f400000) == GR_OK && channel->GetUser(key) == 0.75f,
            "channel user value keeps the 32-bit float representation");
    require(channel->Destroy(key) == 0, "destroy typed animation channel");
    require(channel->GetHeader(&output, key) == &output && output.Kind == 2 &&
            !output.Extra && !output.Typed &&
            output.Instance == reinterpret_cast<FEngineInstance*>(-1),
            "removed channel returns the default descriptor");
}

static void check_utf_paths(ICOManager* manager, const std::filesystem::path& root,
                            const FFileSystemDesc& file_desc, bool timestamped)
{
    // Both UTF variants contain one member. Only the larger nodes carry timestamps.
    const std::uint32_t node_size = timestamped ? 0x2c : 0x0c;
    const std::uint32_t string_offset = 0x38 + 2 * node_size;
    const std::uint32_t header[] = {
        0x20465455, 0x101, 0x38, 0, 0, node_size, string_offset, 0, 0,
        string_offset + 16, 0, 0, 0, 0
    };
    const std::uint32_t compact_nodes[] = {
        0x80000000, 0x0c, 1,
        0, 0, 6
    };
    constexpr WORD date = ((2008 - 1980) << 9) | (4 << 5) | 15;
    constexpr WORD time = (12 << 11) | (30 << 5);
    constexpr auto packed_time = (static_cast<std::uint32_t>(time) << 16) | date;
    const std::uint32_t timestamped_nodes[] = {
        0, 0, 0x10, 0, 0x2c, 0, 0, 0, 0, 0, 0,
        0, 4, 0x80, 0, 0, 6, 6, 6, packed_time, packed_time, packed_time
    };
    constexpr char names[16] = "\0\0\0\0" "0x1234ab";
    constexpr char payload[] = "sample";
    const char* filename = timestamped ? "timed.utf" : "voice.utf";
    const auto archive_path = root / filename;
    {
        std::ofstream output(archive_path, std::ios::binary);
        output.write(reinterpret_cast<const char*>(header), sizeof(header));
        if (timestamped)
            output.write(reinterpret_cast<const char*>(timestamped_nodes), sizeof(timestamped_nodes));
        else
            output.write(reinterpret_cast<const char*>(compact_nodes), sizeof(compact_nodes));
        output.write(names, sizeof(names));
        output.write(payload, sizeof(payload) - 1);
        require(output.good(), "write the synthetic UTF archive");
    }
    fl_port::clear_path_resolve_cache();

    const std::string root_path = root.string();
    FFileSystemDesc root_desc = file_desc;
    root_desc.Path = root_path.c_str();
    IFileSystem* directory = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&root_desc),
                                    reinterpret_cast<void**>(&directory)) == GR_OK &&
            directory, "DOS data directory");

    const std::string absolute = archive_path.string();
    for (const char* path : {filename, absolute.c_str()})
    {
        FFileSystemDesc archive_desc = file_desc;
        archive_desc.Implementation = "UTF";
        archive_desc.Flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN;
        archive_desc.Path = path;
        IFileSystem* archive = nullptr;
        require(directory->CreateInstance(reinterpret_cast<AGGDESC*>(&archive_desc),
                                          reinterpret_cast<void**>(&archive)) == GR_OK &&
                archive, "open UTF archive from the DOS directory");

        FFileSystemDesc member_desc = archive_desc;
        member_desc.Path = "0x1234AB";
        IFileSystem* member = nullptr;
        require(archive->CreateInstance(reinterpret_cast<AGGDESC*>(&member_desc),
                                        reinterpret_cast<void**>(&member)) == GR_OK &&
                member, path[0] == '/' ? "absolute UTF path resolves the voice member"
                                       : "relative UTF path resolves the voice member");
        char actual[sizeof(payload)]{};
        unsigned long read = 0;
        require(member->Read(0, actual, sizeof(payload) - 1, &read, 0) == 1 &&
                read == sizeof(payload) - 1 && std::strcmp(actual, payload) == 0,
                "the voice member contains the expected bytes");
        unsigned long high = 1;
        require(member->GetFilePosition(0, &high) == sizeof(payload) - 1 && high == 0,
                "UTF member position publishes both words");
        const int entry_handle = archive->OpenByDesc(&member_desc);
        require(entry_handle != -1, "open UTF member for mapping on the archive");
        const int mapping = archive->CreateMapping(entry_handle, 0, PAGE_READONLY, 0, 0, 0);
        require(mapping != -1 && archive->CloseFile(entry_handle) == 1,
                "retain the mapped member after closing its file handle");
        const auto offset = archive->MapFileView(mapping, FILE_MAP_READ, 0, 2, 3);
        require(offset != 0 && offset != -1 &&
                std::memcmp(reinterpret_cast<const void*>(offset), payload + 2, 3) == 0,
                "map a UTF member subrange without its original handle");
        require(archive->UnmapFileView(reinterpret_cast<const void*>(offset)) == 1 &&
                archive->CloseFile(mapping) == 1, "release the UTF mapping");
        if (timestamped)
        {
            FILETIME actual_time{}, expected_time{};
            require(DosDateTimeToFileTime(date, time, &expected_time) != 0 &&
                    member->GetFileTimes(0, nullptr, nullptr, &actual_time) == 1 &&
                    actual_time.dwHighDateTime == expected_time.dwHighDateTime &&
                    actual_time.dwLowDateTime == expected_time.dwLowDateTime,
                    "read the UTF member's packed timestamp");
        }
        require(member->Release() == 0, "release the UTF member");
        require(archive->Release() == 0, "release the UTF archive");
    }
    require(directory->Release() == 0, "release the DOS data directory");
}

static void check_mem_growth(ICOManager* manager)
{
    FFileSystemDesc desc{};
    desc.Size = kFileSystemDescMemorySize;
    desc.ComponentName = "FileSystem";
    desc.Implementation = "MEM";
    desc.Access = GENERIC_READ | GENERIC_WRITE;
    desc.Creation = CREATE_ALWAYS;
    IFileSystem* file = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&desc),
                                   reinterpret_cast<void**>(&file)) == GR_OK && file,
            "create growable MEM file");
    constexpr char prefix[] = "MEM";
    const std::string tail(70000, 'x');
    unsigned long written = 0;
    require(file->Write(0, prefix, sizeof(prefix), &written, nullptr) == 1 &&
            written == sizeof(prefix) &&
            file->Write(0, tail.data(), tail.size(), &written, nullptr) == 1 &&
            written == tail.size(), "write beyond the first MEM allocation");
    unsigned long high = 1;
    require(file->GetSize(0, &high) == sizeof(prefix) + tail.size() && high == 0 &&
            file->SeekFile(0, 0, &high, FILE_BEGIN) == 0 && high == 0,
            "publish MEM length and rewind");
    char actual[sizeof(prefix)]{};
    unsigned long read = 0;
    require(file->Read(0, actual, sizeof(actual), &read, 0) == 1 &&
            read == sizeof(actual) && std::memcmp(actual, prefix, sizeof(prefix)) == 0,
            "growable MEM file retains bytes across reallocation");
    require(file->Release() == 0, "release the MEM file");
}

static void check_animation_channel(ICOManager* manager, FFileSystemDesc directory_desc,
                                    bool event_channel)
{
    const std::uint32_t header[] = {event_channel ? 3u : 2u, 0x3e800000,
                                   event_channel ? 8u : 2u};
    const float positions[] = {1.0f, 2.0f, 3.0f, -4.0f, 5.0f, 6.0f};
    const std::uint32_t events[] = {0, 4, 8, 0x12345678, 0xabcdef01, 0x89123456};
    const std::filesystem::path root(directory_desc.Path);
    {
        std::ofstream header_file(root / "Header", std::ios::binary);
        header_file.write(reinterpret_cast<const char*>(header), sizeof(header));
        require(header_file.good(), "write animation channel header");
        std::ofstream frames_file(root / "Frames", std::ios::binary);
        if (event_channel)
            frames_file.write(reinterpret_cast<const char*>(events), sizeof(events));
        else
            frames_file.write(reinterpret_cast<const char*>(positions), sizeof(positions));
        require(frames_file.good(), "write animation channel frames");
    }
    IFileSystem* directory = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&directory_desc),
                                    reinterpret_cast<void**>(&directory)) == GR_OK &&
            directory, "open animation channel directory");
    AGGDESC channel_desc{sizeof(AGGDESC), "ChannelArchetype"};
    IChannelArchetype* channel = nullptr;
    require(manager->CreateInstance(&channel_desc, reinterpret_cast<void**>(&channel)) ==
            GR_OK && channel, "create animation channel archetype");
    require(channel->Load(directory) == GR_OK, "load a three-word channel header");
    constexpr std::uint32_t guard = 0xa5a5a5a5;
    alignas(unsigned long) std::uint32_t flags[]{0, guard};
    float duration = 0.0f;
    const unsigned char* frame = nullptr;
    require(channel->GetFlags(flags) == GR_OK && flags[0] == header[2] && flags[1] == guard,
            "channel flags occupy a single word");
    require(channel->GetDuration(&duration) == GR_OK && duration == (header[0] - 1) * 0.25f,
            "channel keeps its sample interval");
    require(channel->GetFrame(1, &frame) == GR_OK && frame, "channel locates the final key");
    if (event_channel)
    {
        struct
        {
            FChannelEventKey Key;
            std::uintptr_t Canary;
        } result{{}, 0xaabbccdd};
        alignas(unsigned long) std::uint32_t count[]{0, guard};
        require(channel->CollectAt(0.25f, &result.Key, 1, count) == GR_OK &&
                count[0] == 1 && count[1] == guard,
                "collect the exact event key");
        require(result.Key.Time == 0.25f && result.Key.Data == frame + 8 &&
                std::memcmp(result.Key.Data, events + 4, sizeof(events[4])) == 0 &&
                result.Canary == 0xaabbccdd, "event relocation preserves the address and output bounds");
        require(channel->CollectRange(0.0f, 0.5f, &result.Key, 1, count) == GR_OK &&
                count[0] == 1 && count[1] == guard &&
                result.Key.Time == 0.25f && result.Key.Data == frame + 8 &&
                result.Canary == 0xaabbccdd, "collect the interior event in a forward range");
        require(channel->CollectRange(0.5f, 0.0f, &result.Key, 1, count) == GR_OK &&
                count[0] == 1 && count[1] == guard &&
                result.Key.Time == 0.25f && result.Key.Data == frame + 8 &&
                result.Canary == 0xaabbccdd, "collect the interior event in a reverse range");
    }
    else
        require(std::memcmp(frame, positions + 3, 3 * sizeof(float)) == 0,
                "channel locates the final position key");
    channel->Release();
    directory->Release();
}

int main(int argc, char** argv)
{
    require(argc == 2 || argc == 3, "usage: core-modules <module-directory> [game-data-file]");
    require(FL_ModuleInitialize(nullptr) == 1, "DACOM initialization");
    auto* manager = DACOM_Acquire();
    require(manager != nullptr, "DACOM manager");
    const std::string config = std::string("[DACOM]\nIgnoreDACOMEnv=true\nDllPath=") +
        argv[1] + "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n";
    require(manager->SetINIConfig(config.c_str(), 2) >= 0, "INI configuration");
    for (const char* name : {"FileSystem", "3DMathEngine", "Engine", "Animation", "SystemContainer"})
    {
        int count = 0;
        require(manager->EnumerateComponents(name, count_factory, &count) >= 0 && count > 0,
                name);
    }
    check_factory_priority(manager);
    AGGDESC unknown{sizeof(AGGDESC), "NoSuchComponent"};
    void* absent = nullptr;
    require(manager->CreateInstance(&unknown, &absent) < 0 && !absent, "unknown factory rejection");
    require(manager->AddLibrary("NoSuchModule.dll") < 0, "missing module rejection");

    FMathDesc math_desc{sizeof(FMathDesc), "3DMathEngine", "x86"};
    I3DMathEngine* math = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&math_desc),
                                  reinterpret_cast<void**>(&math)) >= 0 && math, "math factory");
    const FMatrix scale{{{2, 0, 0}, {0, 3, 0}, {0, 0, 4}}};
    FVector result{};
    require(math->TransformMatrix(result, scale, FVector{1, 2, 3}) >= 0 &&
            result.X == 2 && result.Y == 6 && result.Z == 12, "math vtable transform");
    require(math->Det(scale) == 24, "math determinant");
    math->Release();

    for (const char* factory : {"Animation", "Hardpoint"})
    {
        FEngineComponentDesc desc{};
        desc.Size = sizeof(desc);
        desc.Name = factory;
        IDAComponent* object = nullptr;
        require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&desc),
                                       reinterpret_cast<void**>(&object)) >= 0 && object,
                "real animation/hardpoint factory");
        const char* nestedIid = std::strcmp(factory, "Animation") == 0 ? Iids::Channel : Iids::EngineComponent;
        const char* primaryIid = std::strcmp(factory, "Animation") == 0 ? Iids::Animation2 : Iids::Hardpoint;
        IDAComponent* nested = nullptr;
        require(object->QueryInterface(nestedIid, reinterpret_cast<void**>(&nested)) >= 0 && nested && nested != object,
                "native nested facet query");
        IDAComponent* recovered = nullptr;
        require(nested->QueryInterface(primaryIid, reinterpret_cast<void**>(&recovered)) >= 0 && recovered == object,
                "nested facet recovers the actual controlling object");
        recovered->Release();
        if (std::strcmp(factory, "Animation") == 0)
        {
            check_channel_binding(static_cast<IChannel*>(nested));
            auto* animation = static_cast<IAnimation2*>(object);
            void* script = animation->CreateEmptyScript();
            require(script && script != G_InvalidEngineHandle, "create empty animation script");
            constexpr std::uint32_t guard = 0xa5a5a5a5;
            alignas(unsigned long) std::uint32_t count[]{guard, guard};
            require(animation->GetScriptNameCount(script, count) == 0 &&
                    count[0] == 0 && count[1] == guard, "script name count occupies a single word");
            require(animation->CloseScript(script) == GR_OK, "close empty animation script");
        }
        nested->Release();
        require(object->Release() == 0, "facet references release the actual object");
    }

    char temp[] = "/tmp/fl-core-modules-XXXXXX";
    require(mkdtemp(temp) != nullptr, "fixture directory");
    const auto file_path = std::filesystem::path(temp) / "Payload.BIN";
    { std::ofstream file(file_path, std::ios::binary); file << "native core fixture"; }
    const std::string requested = (std::filesystem::path(temp) / "payload.bin").string();
    FFileSystemDesc file_desc{};
    file_desc.Size = kFileSystemDescExtendedSize;
    file_desc.ComponentName = "FileSystem";
    file_desc.Implementation = "DOS";
    file_desc.Path = requested.c_str();
    file_desc.Access = GENERIC_READ;
    file_desc.ShareMode = FILE_SHARE_READ;
    file_desc.Creation = OPEN_EXISTING;
    file_desc.Field30 = 0xffffffff;
    IFileSystem* file = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&file_desc),
                                   reinterpret_cast<void**>(&file)) >= 0 && file, "DOS file factory");
    char data[32]{};
    unsigned long read = 0;
    require(file->GetSize(0, nullptr) == 19, "DOS file size");
    require(file->Read(0, data, 19, &read, 0) == 1 && read == 19 &&
            std::strcmp(data, "native core fixture") == 0, "DOS file contents");
    const std::uint32_t mapping = static_cast<std::uint32_t>(file->CreateMapping(0, 0, 0, 0, 0, 0));
    require(mapping != 0 && mapping != 0xffffffffUL, "actual DOS mapping handle");
    const std::intptr_t view = file->MapFileView(mapping, 4, 0, 0, 19);
    require(view != 0 && view != -1 &&
            std::memcmp(reinterpret_cast<const void*>(view), "native core fixture", 19) == 0,
            "mapping returns an entire readable native address");
    require(file->MapFileView(mapping, 4, 0, 7, 4) == view + 7 &&
            std::memcmp(reinterpret_cast<const void*>(view + 7), "core", 4) == 0,
            "mapping view offset preserves pointer bits");
    require(file->MapReadOnlyView(mapping) == reinterpret_cast<void*>(view),
            "read-only mapping preserves the complete address");
    require(file->UnmapFileView(reinterpret_cast<const void*>(view)) == 1 &&
                file->CloseFile(mapping) == 1, "mapping token lifetime cleanup");
    require(file->MapFileView(mapping, 4, 0, 0, 1) == -1,
            "released mapping token is rejected");
    require(file->MapReadOnlyView(mapping) == nullptr &&
                file->MapReadOnlyView(0) == nullptr &&
                file->MapReadOnlyView(UINT32_MAX) == nullptr,
            "read-only mapping converts failure results to null");
    require(file->AddRef() == 2, "hold independent parent reference");
    FFileSystemDesc nested_desc = file_desc;
    nested_desc.Parent = file;
    nested_desc.Extra = 0;
    IFileSystem* nested = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&nested_desc),
                                   reinterpret_cast<void**>(&nested)) >= 0 && nested,
            "nested DOS factory");
    require(nested->Release() == 0, "nested child final release");
    require(file->AddRef() == 3, "nested child balances one parent reference");
    file->Release();
    file->Release();
    file->Release();
    const auto large_path = std::filesystem::path(temp) / "Large.bin";
    {
        std::ofstream output(large_path, std::ios::binary);
        output.seekp(std::streamoff{1} << 32);
        output.put('F');
        require(output.good(), "write the DOS file tail above 4 GiB");
    }
    const std::string large_filename = large_path.string();
    FFileSystemDesc large_desc = file_desc;
    large_desc.Path = large_filename.c_str();
    IFileSystem* large_file = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&large_desc),
                                    reinterpret_cast<void**>(&large_file)) == GR_OK &&
            large_file, "open a DOS file larger than 4 GiB");
    unsigned long high = 0;
    require(large_file->GetSize(0, &high) == 1 && high == 1, "get the complete DOS file size");
    require(large_file->SeekFile(0, 0, &high, FILE_BEGIN) == 0 && high == 1 &&
            large_file->GetFilePosition(0, &high) == 0 && high == 1,
            "seek to a DOS file position above 4 GiB");
    char tail = 0;
    require(large_file->Read(0, &tail, 1, &read, 0) == 1 && read == 1 && tail == 'F' &&
            large_file->GetFilePosition(0, &high) == 1 && high == 1,
            "read the DOS file tail and retain the high position word");
    high = 0;
    require(large_file->SeekFile(0, 1, &high, FILE_END) == 0 && high == 1,
            "seek back one byte from the DOS file end");
    require(large_file->Release() == 0, "release the large DOS file");
    check_utf_paths(manager, temp, file_desc, false);
    check_utf_paths(manager, temp, file_desc, true);
    check_mem_growth(manager);
    file_desc.Path = temp;
    check_animation_channel(manager, file_desc, false);
    check_animation_channel(manager, file_desc, true);
    std::filesystem::remove_all(temp);

    if (argc == 3)
    {
        file_desc.Path = argv[2];
        file = nullptr;
        require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&file_desc),
                                       reinterpret_cast<void**>(&file)) >= 0 && file,
                "user DATA file factory");
        const unsigned long size = file->GetSize(0, nullptr);
        require(size != 0xffffffff && size > 0, "user DATA file size");
        const unsigned long amount = size < sizeof(data) ? size : sizeof(data);
        read = 0;
        require(file->Read(0, data, amount, &read, 0) == 1 && read == amount,
                "user DATA file read");
        file->Release();
        std::printf("User DATA read passed: %s (%lu bytes; read %lu)\n", argv[2], size, read);
    }

    require(manager->RemoveLibrary("x86math.dll") >= 0, "configured module identity on removal");
    int count = 0;
    manager->EnumerateComponents("3DMathEngine", count_factory, &count);
    require(count == 0, "unloaded math factory removed");
    require(manager->AddLibrary("x86math.dll") >= 0, "module reload");
    math = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&math_desc),
                                  reinterpret_cast<void**>(&math)) >= 0 && math, "reloaded factory");
    require(math->Det(scale) == 24, "reloaded math vtable");
    math->Release();
    require(manager->Shutdown() >= 0, "manager shutdown");
    FL_ModuleShutdown();
    std::puts("Native DACOM + ReadFile + x86math + EngBase + system integration passed");
}
