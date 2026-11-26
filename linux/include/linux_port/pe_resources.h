#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace fl_port {

// Resource identifiers are UTF-16 strings or numeric PE IDs, independent of
// the host wchar_t width. Resource payloads are never mapped as executable code.
using ResourceIdentifier = std::variant<std::uint32_t, std::u16string>;
struct PEResource {
  ResourceIdentifier type;
  ResourceIdentifier name;
  std::uint16_t language;
  std::uint32_t codepage;
  std::vector<std::byte> bytes;
};

// Throws std::exception on malformed images/trees or I/O failure. An image with
// no resource directory is valid and yields an empty vector. Returned data owns
// its bytes and no longer depends on the input stream or PE parser objects.
std::vector<PEResource> read_pe_resources(const std::filesystem::path& path);
std::vector<PEResource> read_resource_pack(const std::filesystem::path& path);
void write_resource_pack(const std::filesystem::path& path,
                         const std::vector<PEResource>& entries);

} // namespace fl_port
