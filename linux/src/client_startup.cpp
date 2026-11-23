#include "linux_port/client_startup.h"
#include "linux_port/path_util.h"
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
bool probe_client_data(const char* configured,std::string& resolved,std::string& error) {
    resolved.clear();
    const char* override=std::getenv("FREELANCER_DATA");
    const char* requested=override ? override : configured;
    if (!requested || !*requested) {
        error="DATA path is empty or exceeds the legacy configuration capacity";return false;
    }
    std::error_code status;
    const auto cwd=std::filesystem::current_path(status);
    if (status) { error="cannot read runtime working directory: "+status.message();return false; }
    const auto root=resolve_path_case_insensitive(cwd,requested);
    if (!root || !std::filesystem::is_directory(*root,status)) {
        error="DATA directory not found: "+std::string(requested);return false;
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
}
