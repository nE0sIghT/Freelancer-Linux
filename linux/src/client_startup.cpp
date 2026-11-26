#include "linux_port/client_startup.h"
#include "linux_port/path_util.h"
#include "linux_port/xdg_config.h"
#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace fl_port {
bool prepare_client_data_override(const char* path,std::string& error) {
    if (!path || !*path) { error="DATA override is empty";return false; }
    std::error_code status;
    const auto absolute=std::filesystem::absolute(path,status);
    if (status) { error="cannot resolve DATA override: "+status.message();return false; }
    if (setenv("FREELANCER_DATA",absolute.c_str(),1)!=0) {
        error="cannot store DATA override";return false;
    }
    return true;
}
namespace {
bool probe_directory(const std::string& requested,std::string& resolved,std::string& error) {
    if (requested.empty()) {
        error="DATA path is empty or exceeds the legacy configuration capacity";return false;
    }
    std::error_code status;
    const auto cwd=std::filesystem::current_path(status);
    if (status) { error="cannot read runtime working directory: "+status.message();return false; }
    const auto root=resolve_path_case_insensitive(cwd,requested);
    if (!root || !std::filesystem::is_directory(*root,status)) {
        error="DATA directory not found: "+requested;return false;
    }
    const auto canonical=std::filesystem::canonical(*root,status);
    if (status) { error="cannot resolve DATA directory: "+status.message();return false; }
    const auto path=canonical.string();
    // DisplaySettings stores a fixed 0x104-byte path. Never silently truncate
    // a native override into a different directory or change shared layouts.
    if (path.size()>=0x104) {
        error="DATA path exceeds the current 259-byte engine limit";return false;
    }
    const auto marker=resolve_path_case_insensitive(canonical,
        "CHARACTERS/ANIMATIONS/FACIALMALE.ANM");
    if (!marker || !std::filesystem::is_regular_file(*marker,status)) {
        error="DATA startup marker is missing: "+path+"/CHARACTERS/ANIMATIONS/FACIALMALE.ANM";
        return false;
    }
    resolved=path;
    return true;
}

bool default_ini_path(const std::string& path) {
    auto normalized = normalize_path_separators(path);
    for (auto& ch : normalized) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return normalized == "../data" || normalized == "../data/";
}
}

bool probe_client_data(const char* configured,std::string& resolved,std::string& error) {
    resolved.clear();
    error.clear();
    if (const auto* override = std::getenv("FREELANCER_DATA"))
        return probe_directory(override, resolved, error);
    const std::string ini = configured ? configured : "";
    if (!default_ini_path(ini)) return probe_directory(ini, resolved, error);

    std::filesystem::path user = XdgConfig().base_dir(XdgDir::Data);
    if (!user.is_absolute()) {
        const auto* home = std::getenv("HOME");
        user = home ? std::filesystem::path(home) / ".local/share" : std::filesystem::path();
    }
    if (user.is_absolute() &&
        probe_directory((user / "freelancer/game/DATA").string(), resolved, error))
        return true;

#ifdef FL_SYSTEM_GAME_DATA_ROOT
    if (probe_directory((std::filesystem::path(FL_SYSTEM_GAME_DATA_ROOT) / "DATA").string(),
                        resolved, error))
        return true;
#endif

    const auto* system = std::getenv("XDG_DATA_DIRS");
    std::string dirs = system && *system ? system : "/usr/local/share:/usr/share";
    for (std::size_t start = 0; start < dirs.size();) {
        const auto end = dirs.find(':', start);
        std::filesystem::path base = dirs.substr(start, end - start);
        if (base.is_absolute() &&
            probe_directory((base / "freelancer/game/DATA").string(), resolved, error))
            return true;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return probe_directory(ini, resolved, error);
}
}
