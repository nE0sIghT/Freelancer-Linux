#include "linux_port/module_loader.h"
#include "rpc_iclient.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

extern "C" IChatClient* GetChatClientInterface();

static void require(bool value, const char* message)
{
    if (!value)
    {
        std::fprintf(stderr, "client module identity: %s\n", message);
        std::exit(1);
    }
}

int main(int argc, char** argv)
{
    require(argc == 3, "module directory and scenario");
    const auto modules = std::filesystem::absolute(argv[1]);
    const auto executable = std::filesystem::read_symlink("/proc/self/exe");
    std::filesystem::current_path(modules);
    const std::string mode = argv[2];
    using ClientGetter = IClient* (*)();
    using ChatGetter = IChatClient* (*)();
    std::array<char, 4096> path{};

    if (mode == "module")
    {
        auto first = LoadLibraryA("rpclocal.dll");
        require(first != nullptr, "real RPCLocal loads");
        require(GetModuleFileNameA(first, path.data(), path.size()) != 0,
                "RPCLocal handle resolves its own filename");
        require(std::filesystem::equivalent(path.data(), modules / "librpclocal.so"),
                "RPCLocal filename is its ELF library, not the client executable");
        require(GetModuleHandleA("RPCLocal.dll") == first, "named lookup borrows the loaded handle");
        auto second = LoadLibraryA(path.data());
        require(second == first, "forwarded module filename reloads the same RPCLocal");
        auto proxy = reinterpret_cast<ClientGetter>(GetProcAddress(second, "GetClientInterface"));
        require(proxy && proxy() != GetClientInterface(), "real proxy and real client stay distinct");
        fl_port::ModuleHandle elf_module;
        elf_module.native = second;
        require(fl_port::get_module_symbol(elf_module, "puts") != nullptr &&
                !GetProcAddress(second, "puts") && GetLastError() == 127,
                "Win32 lookup excludes exports of ELF dependencies");

        std::array<char, 5> short_path{'x', 'x', 'x', 'x', 'z'};
        SetLastError(0);
        require(GetModuleFileNameA(first, short_path.data(), 4) == 4 &&
                short_path[3] == 0 && short_path[4] == 'z' && GetLastError() == 122,
                "short path reports the native truncation contract");
        require(FreeLibrary(second) && GetModuleHandleA("rpclocal.dll") == first,
                "one owned reference remains after releasing the second load");
        require(FreeLibrary(first) && !GetModuleHandleA("rpclocal.dll"),
                "borrowed lookup did not keep the module loaded");
    }
    else
    {
        require(mode == "main" || mode == "main-load", "known scenario");
        auto module = mode == "main" ? GetModuleHandleA(nullptr) : LoadLibraryA(executable.c_str());
        require(module != nullptr, "current ELF executable is available as a module");
        require(GetModuleFileNameA(module, path.data(), path.size()) == executable.string().size() &&
                std::filesystem::equivalent(path.data(), executable), "main handle resolves its filename");
        auto client = reinterpret_cast<ClientGetter>(GetProcAddress(module, "GetClientInterface"));
        auto chat = reinterpret_cast<ChatGetter>(GetProcAddress(module, "GetChatClientInterface"));
        require(client && chat && client() == GetClientInterface() && chat() == GetChatClientInterface(),
                "actual original client exports resolve from its module handle");
        if (mode == "main-load")
        {
            auto again = LoadLibraryA(executable.c_str());
            require(again == module && FreeLibrary(again) && FreeLibrary(module),
                    "owned executable references balance without unloading the process");
        }
        require(GetModuleHandleA(nullptr) == module && GetProcAddress(module, "GetClientInterface"),
                "borrowed process module remains usable");
    }
    char invalid = 'x';
    require(GetModuleFileNameA(reinterpret_cast<HMODULE>(0x101), &invalid, 1) == 0 &&
            invalid == 0 && GetLastError() == 6, "unknown module handle is rejected");
    std::puts("original client module identity passed");
}
