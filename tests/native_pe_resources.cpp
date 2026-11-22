#include "linux_port/pe_resources.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace {
void check(bool value, const char* what) {
  if (!value) throw std::runtime_error(what);
}
std::uint32_t u32(const std::vector<unsigned char>& v, std::size_t p) {
  check(p + 4 <= v.size(), "fixture read bound");
  return std::uint32_t(v[p]) | std::uint32_t(v[p+1]) << 8 |
      std::uint32_t(v[p+2]) << 16 | std::uint32_t(v[p+3]) << 24;
}
void put32(std::vector<unsigned char>& v, std::size_t p, std::uint32_t n) {
  check(p + 4 <= v.size(), "fixture write bound");
  for (unsigned i = 0; i != 4; ++i) v[p+i] = (n >> (8*i)) & 255;
}
void expect_rejected(const std::filesystem::path& path,
                     const std::vector<unsigned char>& v) {
  { std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(v.data()), v.size()); }
  bool rejected = false;
  try { (void)fl_port::read_pe_resources(path); }
  catch (const std::exception&) { rejected = true; }
  std::filesystem::remove(path);
  check(rejected, "malformed resource image accepted");
}
const fl_port::PEResource* find(const std::vector<fl_port::PEResource>& entries,
    fl_port::ResourceIdentifier type, fl_port::ResourceIdentifier name,
    unsigned language) {
  for (const auto& entry : entries)
    if (entry.type == type && entry.name == name && entry.language == language)
      return &entry;
  return nullptr;
}
std::u16string table_string(const fl_port::PEResource& block, unsigned index) {
  std::u16string words;
  check(block.bytes.size() % 2 == 0, "odd string table bytes");
  for (std::size_t p = 0; p < block.bytes.size(); p += 2)
    words.push_back(std::to_integer<unsigned char>(block.bytes[p]) |
        unsigned(std::to_integer<unsigned char>(block.bytes[p+1])) << 8);
  std::size_t p = 0;
  for (unsigned i = 0; i <= index; ++i) {
    check(p < words.size(), "string length bound");
    auto size = words[p++];
    check(size <= words.size() - p, "string data bound");
    if (i == index) return words.substr(p, size);
    p += size;
  }
  throw std::runtime_error("unreachable string");
}
}
int main(int argc, char** argv) try {
  check(argc == 2, "resource image argument");
  const auto entries = fl_port::read_pe_resources(argv[1]);
  check(entries.size() == 7, "resource leaf count");
  auto string = [&](unsigned id, unsigned lang) {
    auto* block = find(entries, std::uint32_t(6), std::uint32_t(id/16+1), lang);
    check(block != nullptr, "missing string block");
    return table_string(*block, id % 16);
  };
  check(string(1, 0x409) == u"Alpha", "English string");
  check(string(19, 0x409) == u"Sparse Ω", "sparse Unicode string");
  check(string(4095, 0x409) == u"Last 🚀", "supplementary Unicode string");
  check(string(1, 0x419) == u"Привет", "Russian string");
  check(string(2, 0x409).empty(), "sparse empty slot");
  auto* named = find(entries, std::uint32_t(10), std::u16string(u"NAMEDPAYLOAD"), 0x409);
  check(named && named->bytes == std::vector<std::byte>{std::byte{0x34},
      std::byte{0x12}, std::byte{0xcd}, std::byte{0xab}}, "named binary payload");
  auto* html = find(entries, std::uint32_t(23), std::uint32_t(77), 0x409);
  check(html && html->bytes.size() == 52 && html->bytes[0] == std::byte{0xff}
      && html->bytes[1] == std::byte{0xfe}, "raw UTF16 infocard bytes");
  const std::u16string raw_expected = u"\ufeff<RDL><TEXT>Ω</TEXT></RDL>";
  check(html->bytes.size() == raw_expected.size() * 2, "raw text size");
  for (std::size_t i = 0; i < raw_expected.size(); ++i) {
    check(std::to_integer<unsigned char>(html->bytes[2*i]) ==
          (raw_expected[i] & 255) &&
          std::to_integer<unsigned char>(html->bytes[2*i+1]) ==
          (raw_expected[i] >> 8), "exact raw UTF16 infocard bytes");
  }
  auto badpath = std::filesystem::path(argv[1]).concat(".bad");
  std::ifstream f(argv[1], std::ios::binary);
  std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(f), {}};
  for (std::size_t n : {0u, 1u, 63u, 127u, 255u}) {
    auto truncated = bytes;
    truncated.resize(n);
    expect_rejected(badpath, truncated);
  }
  auto wrong_magic = bytes;
  wrong_magic[0] = 'Q';
  expect_rejected(badpath, wrong_magic);
  // Locate the actual linker-produced resource section through its COFF header.
  const auto pe = u32(bytes, 0x3c);
  const auto section = pe + 24 + (bytes[pe+20] | unsigned(bytes[pe+21]) << 8);
  check(bytes[section] == '.', "fixture first section");
  const auto raw = u32(bytes, section+20);
  auto cycle = bytes;
  put32(cycle, raw+20, 0x80000000u); // root entry points to its own directory
  expect_rejected(badpath, cycle);
  auto missing_payload = bytes;
  missing_payload.resize(raw + 32);
  expect_rejected(badpath, missing_payload);
  std::puts("PE resources: RC strings, languages, named data and malformed trees OK");
  return 0;
} catch (const std::exception& e) {
  std::fprintf(stderr, "PE resources: %s\n", e.what());
  return 1;
}
