#pragma once
#include <string>

namespace fl_port {
// Called before WinMain changes cwd: native CLI/environment paths are relative
// to the invoking directory. The legacy INI path remains relative to bin/.
bool prepare_client_data_override(const char* path,std::string& error);
// Resolve the effective DATA root and the original startup marker. This checks
// file availability only, not ANM validity or a playable installation.
bool probe_client_data(const char* configured,std::string& resolved,std::string& error);

enum class DataLanguageResult { Ready, Cancelled, Error };
DataLanguageResult select_client_data_language(std::string& resolved, bool interactive,
                                               std::string& error);
}
