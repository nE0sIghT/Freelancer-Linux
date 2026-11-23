#pragma once
#include <filesystem>
#include <string>
namespace fl_port {
enum class LicenseDecision { Accepted, Declined, Error };
// Show the converted license and require explicit consent once per text hash.
// Errors never record consent; the native profile is independent of retail DLLs.
LicenseDecision accept_client_license(const std::filesystem::path& document,std::string& error);
}
