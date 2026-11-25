#include "linux_port/path_util.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace fs = std::filesystem;
static void Require(bool ok, const char* label) {
    if (!ok) { std::fprintf(stderr, "DATA resolver: %s\n", label); std::exit(1); }
}
int main() {
    char pattern[] = "/tmp/fl-data-resolver-XXXXXX";
    Require(mkdtemp(pattern) != nullptr, "create fixture");
    const fs::path base(pattern), previous = fs::current_path();
    const auto runtime = base / "runtime/bin";
    const auto data = base / "external root/DATA";
    fs::create_directories(runtime);
    fs::create_directories(data / "INTERFACE");
    fs::create_directories(base / "runtime/Data");
    fs::create_directories(base / "runtime/Data2");
    fs::create_directories(runtime / "saves");
    std::ofstream(data / "INTERFACE/optlist.ini") << "external";
    std::ofstream(data / "initialworld.ini") << "world";
    std::ofstream(base / "runtime/Data/legacy.ini") << "legacy";
    std::ofstream(base / "runtime/Data2/local.ini") << "local";
    std::ofstream(runtime / "saves/Existing.fl") << "save";
    fs::current_path(runtime);
    auto same = [&](std::string_view input, const fs::path& expected,
                    const std::string& root, fl_port::ResolveOptions opts = {}) {
        const auto got = fl_port::resolve_data_relative_path(root, input, opts);
        Require(got && *got == expected, std::string(input).c_str());
    };
    same("../Data/interface/optlist.ini", data / "INTERFACE/optlist.ini", data.string());
    same(R"(..\dAtA\INTERFACE\OPTLIST.INI)", data / "INTERFACE/optlist.ini", data.string());
    same("../DATA/InitialWorld.ini", data / "initialworld.ini", data.string());
    same("../Data", data, data.string());
    same("../Data/interface/optlist.ini", data / "INTERFACE/optlist.ini",
         fs::relative(data, runtime).string());
    same((data / "INTERFACE/optlist.ini").string(), data / "INTERFACE/optlist.ini", "/absent");
    same("../Data2/local.ini", base / "runtime/Data2/local.ini", data.string());
    same("saves/existing.FL", runtime / "saves/Existing.fl", data.string());
    same("../Data/legacy.ini", base / "runtime/Data/legacy.ini", "");
    Require(!fl_port::resolve_data_relative_path(data.string(), "../Data/legacy.ini"),
            "missing external file must not fall back to legacy DATA");
    same("../Data/legacy.ini", data / "legacy.ini", data.string(), {true});
    same("saves/New.fl", runtime / "saves/New.fl", data.string(), {true});
    Require(!fs::exists(runtime / "saves/New.fl") && !fs::exists(data / "legacy.ini"),
            "resolution must not create files");
    Require(!fl_port::resolve_data_relative_path(data.string(), "../Data/absent.ini"),
            "missing file remains missing");
    fs::current_path(previous);
    fl_port::clear_path_resolve_cache();
    fs::remove_all(base);
    std::puts("DATA resolver contracts passed");
}
