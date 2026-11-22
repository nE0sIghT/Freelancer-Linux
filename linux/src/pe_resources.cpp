#include "linux_port/pe_resources.h"

#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>

#include "buffers/input_stream_buffer.h"
#include "pe_bliss2/image/image_loader.h"
#include "pe_bliss2/resources/resource_directory_loader.h"

namespace fl_port {
namespace {
using namespace pe_bliss::resources;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
ResourceIdentifier identifier(const resource_directory_entry_details& entry) {
  require(!entry.has_errors(), "Invalid PE resource entry");
  if (entry.has_id()) return entry.get_id();
  require(entry.is_named(), "Missing PE resource identifier");
  return entry.get_name().value();
}
const resource_directory_details& directory(
    const resource_directory_entry_details& entry) {
  require(entry.has_directory(), "Invalid PE resource directory depth or cycle");
  const auto& result = entry.get_directory();
  require(!result.has_errors(), "Invalid PE resource directory");
  return result;
}
} // namespace

std::vector<PEResource> read_pe_resources(const std::filesystem::path& path) {
  auto stream = std::make_shared<std::ifstream>(path, std::ios::binary);
  require(stream->is_open(), "Cannot open PE resource image");
  auto buffer = std::make_shared<buffers::input_stream_buffer>(stream);
  auto image = pe_bliss::image::image_loader::load(buffer);
  if (!image) std::rethrow_exception(image.fatal_error);
  auto resources = pe_bliss::resources::load(image.image,
      {.include_headers = true, .allow_virtual_data = false,
       .copy_raw_data = true});
  std::vector<PEResource> result;
  if (!resources) return result;
  require(!resources->has_errors(), "Invalid PE resource root");
  for (const auto& type_entry : resources->get_entries()) {
    auto type = identifier(type_entry);
    for (const auto& name_entry : directory(type_entry).get_entries()) {
      auto name = identifier(name_entry);
      for (const auto& lang_entry : directory(name_entry).get_entries()) {
        auto lang = identifier(lang_entry);
        const auto* id = std::get_if<std::uint32_t>(&lang);
        require(id && *id <= 0xffff, "Invalid PE resource language ID");
        require(lang_entry.has_data(), "Invalid PE resource leaf or cycle");
        const auto& data = lang_entry.get_data();
        require(!data.has_errors(), "Invalid PE resource payload");
        result.push_back({type, name, static_cast<std::uint16_t>(*id),
                          data.get_descriptor()->code_page,
                          data.get_raw_data().copied_data()});
      }
    }
  }
  return result;
}
} // namespace fl_port
