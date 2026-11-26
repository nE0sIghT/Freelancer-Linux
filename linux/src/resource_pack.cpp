#include "linux_port/pe_resources.h"

#include <array>
#include <fstream>
#include <stdexcept>

namespace fl_port {
namespace {
constexpr std::array<char, 8> magic{'F', 'L', 'R', 'E', 'S', '0', '0', '1'};
constexpr std::uint32_t named_id = 0x80000000u;

struct Reader {
  std::ifstream input;
  std::uintmax_t remaining;

  void read(void* dest, std::size_t size) {
    if (size > remaining || (size && !input.read(static_cast<char*>(dest), size)))
      throw std::runtime_error("Truncated resource pack");
    remaining -= size;
  }

  std::uint32_t number(unsigned size = 4) {
    unsigned char bytes[4]{};
    read(bytes, size);
    return std::uint32_t(bytes[0]) | std::uint32_t(bytes[1]) << 8 |
           std::uint32_t(bytes[2]) << 16 | std::uint32_t(bytes[3]) << 24;
  }

  ResourceIdentifier identifier() {
    const auto id = number();
    if (!(id & named_id)) return id;
    const auto length = id & ~named_id;
    if (length > 0xffff || length > remaining / 2)
      throw std::runtime_error("Invalid resource name length");
    std::u16string name(length, u'\0');
    for (auto& ch : name) ch = static_cast<char16_t>(number(2));
    return name;
  }
};

void number(std::ostream& out, std::uint32_t value, unsigned size = 4) {
  for (unsigned i = 0; i < size; ++i)
    out.put(static_cast<char>((value >> (8 * i)) & 0xff));
}

void identifier(std::ostream& out, const ResourceIdentifier& identifier) {
  if (const auto* id = std::get_if<std::uint32_t>(&identifier)) {
    if (*id & named_id) throw std::runtime_error("Invalid numeric resource ID");
    number(out, *id);
  } else {
    const auto& name = std::get<std::u16string>(identifier);
    if (name.size() > 0xffff) throw std::runtime_error("Resource name too long");
    number(out, named_id | static_cast<std::uint32_t>(name.size()));
    for (auto ch : name) number(out, ch, 2);
  }
}
} // namespace

std::vector<PEResource> read_resource_pack(const std::filesystem::path& path) {
  Reader reader{std::ifstream(path, std::ios::binary), std::filesystem::file_size(path)};
  std::array<char, magic.size()> header{};
  reader.read(header.data(), header.size());
  if (header != magic) throw std::runtime_error("Invalid resource pack header");
  const auto count = reader.number();
  if (count > reader.remaining / 18) throw std::runtime_error("Invalid resource count");
  std::vector<PEResource> entries;
  entries.reserve(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    PEResource entry{reader.identifier(), reader.identifier(),
                     static_cast<std::uint16_t>(reader.number(2)), reader.number(), {}};
    const auto size = reader.number();
    if (size > reader.remaining) throw std::runtime_error("Invalid resource payload size");
    entry.bytes.resize(size);
    reader.read(entry.bytes.data(), size);
    entries.push_back(std::move(entry));
  }
  if (reader.remaining) throw std::runtime_error("Trailing resource pack bytes");
  return entries;
}

void write_resource_pack(const std::filesystem::path& path,
                         const std::vector<PEResource>& entries) {
  std::ofstream out(path, std::ios::binary);
  out.exceptions(std::ios::failbit | std::ios::badbit);
  out.write(magic.data(), magic.size());
  if (entries.size() > UINT32_MAX) throw std::runtime_error("Too many resources");
  number(out, static_cast<std::uint32_t>(entries.size()));
  for (const auto& entry : entries) {
    identifier(out, entry.type);
    identifier(out, entry.name);
    number(out, entry.language, 2);
    number(out, entry.codepage);
    if (entry.bytes.size() > UINT32_MAX) throw std::runtime_error("Resource payload too large");
    number(out, static_cast<std::uint32_t>(entry.bytes.size()));
    if (!entry.bytes.empty())
      out.write(reinterpret_cast<const char*>(entry.bytes.data()), entry.bytes.size());
  }
  out.close();
}
} // namespace fl_port
