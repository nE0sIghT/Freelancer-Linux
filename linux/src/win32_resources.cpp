#include "linux_port/win32_user.h"
#include "linux_port/path_util.h"
#include "linux_port/pe_resources.h"
#include "linux_port/resource_module.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iconv.h>
#include <locale.h>
#include <wctype.h>
#include <stdexcept>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace {
struct ResourceModule { std::vector<fl_port::PEResource> entries; };
std::mutex resource_mutex;
std::unordered_map<HMODULE, std::unique_ptr<ResourceModule>> modules;
std::unordered_map<HRSRC, HMODULE> resources;

std::optional<fl_port::ResourceIdentifier> identifier(LPCSTR value) {
  const auto numeric = reinterpret_cast<std::uintptr_t>(value);
  if (numeric <= 0xffff) return static_cast<std::uint32_t>(numeric);
  if (value[0] == '#') {
    char* end = nullptr;
    errno = 0;
    auto id = std::strtoul(value + 1, &end, 10);
    if (errno || end == value + 1 || *end || id > 0xffff) return {};
    return static_cast<std::uint32_t>(id);
  }
  // ANSI resource names use Windows-1252. Keep PE UTF-16 names independent of
  // host wchar_t and locale; numeric IDs do not pass through string conversion.
  std::size_t size = std::strlen(value);
  if (size > 0x7fffffff) return {};
  std::vector<char> bytes(size * 2 + 2);
  char* input = const_cast<char*>(value);
  char* output = bytes.data();
  std::size_t room = bytes.size();
  auto converter = iconv_open("UTF-16LE", "WINDOWS-1252");
  if (converter == reinterpret_cast<iconv_t>(-1)) return {};
  const auto converted = iconv(converter, &input, &size, &output, &room);
  iconv_close(converter);
  if (converted == static_cast<std::size_t>(-1)) return {};
  std::u16string name;
  for (auto* p = bytes.data(); p != output; p += 2)
    name.push_back(static_cast<unsigned char>(p[0]) |
        unsigned(static_cast<unsigned char>(p[1])) << 8);
  return name;
}
bool same_identifier(const fl_port::ResourceIdentifier& left,
                     const fl_port::ResourceIdentifier& right) {
  if (left.index() != right.index()) return false;
  if (auto id = std::get_if<std::uint32_t>(&left))
    return *id == std::get<std::uint32_t>(right);
  // Resource names are case-insensitive. Use a fixed native Unicode locale;
  // this does not depend on process-global setlocale or thread scheduling.
  struct CaseLocale {
    locale_t value = newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
    CaseLocale() { if (!value) throw std::runtime_error("Unicode locale unavailable"); }
    ~CaseLocale() { freelocale(value); }
  };
  static const CaseLocale locale;
  const auto& a = std::get<std::u16string>(left);
  const auto& b = std::get<std::u16string>(right);
  auto next = [](const std::u16string& text, std::size_t& offset) {
    std::uint32_t code = text[offset++];
    if (code >= 0xd800 && code <= 0xdbff && offset < text.size() &&
        text[offset] >= 0xdc00 && text[offset] <= 0xdfff)
      code = 0x10000 + ((code - 0xd800) << 10) + (text[offset++] - 0xdc00);
    return code;
  };
  std::size_t i = 0, j = 0;
  while (i < a.size() && j < b.size())
    if (towupper_l(next(a, i), locale.value) != towupper_l(next(b, j), locale.value))
      return false;
  return i == a.size() && j == b.size();
}
const fl_port::PEResource* lookup(HMODULE module, HRSRC resource) {
  auto entry = resources.find(resource);
  if (entry == resources.end() || entry->second != module) return nullptr;
  return static_cast<const fl_port::PEResource*>(resource);
}

HMODULE register_module(std::vector<fl_port::PEResource> entries) {
  auto module = std::make_unique<ResourceModule>();
  module->entries = std::move(entries);
  auto handle = static_cast<HMODULE>(module.get());
  std::lock_guard<std::mutex> lock(resource_mutex);
  auto inserted = modules.emplace(handle, std::move(module));
  try {
    for (auto& entry : inserted.first->second->entries)
      resources.emplace(static_cast<HRSRC>(&entry), handle);
  } catch (...) {
    for (auto& entry : inserted.first->second->entries) resources.erase(&entry);
    modules.erase(handle);
    throw;
  }
  return handle;
}
} // namespace

HMODULE LoadLibraryExA(const char* requested, HANDLE file, DWORD flags) {
  if (file || !requested || !*requested) { SetLastError(87); return nullptr; }
  if (!flags) return LoadLibraryA(requested);
  // Deliberately expose the supported data-file contract, rather than accepting
  // executable loader flags and silently applying different semantics.
  if (flags != LOAD_LIBRARY_AS_DATAFILE) { SetLastError(87); return nullptr; }
  try {
    auto path = fl_port::resolve_path_case_insensitive(
        std::filesystem::current_path(), requested);
    if (!path && std::filesystem::path(requested).extension().empty())
      path = fl_port::resolve_path_case_insensitive(
          std::filesystem::current_path(), std::string(requested) + ".dll");
    if (!path) { SetLastError(2); return nullptr; }
    return register_module(fl_port::read_pe_resources(*path));
  } catch (const std::bad_alloc&) { SetLastError(8); }
    catch (const std::exception&) { SetLastError(193); }
  return nullptr;
}

namespace fl_port {
HMODULE load_game_resource_module(const char* data_root, const char* name) {
  if (!data_root || !*data_root || !name || !*name) {
    SetLastError(87);
    return nullptr;
  }
  try {
    auto filename = std::filesystem::path(normalize_path_separators(name)).filename();
    if (filename.empty() || filename == "." || filename == "..") {
      SetLastError(87);
      return nullptr;
    }
    filename.replace_extension(".flres");
    const auto path = installation_file(data_root, (std::filesystem::path("RESOURCES") / filename).string());
    if (!std::filesystem::is_regular_file(path)) {
      SetLastError(2);
      return nullptr;
    }
    return register_module(read_resource_pack(path));
  } catch (const std::bad_alloc&) { SetLastError(8); }
    catch (const std::exception&) { SetLastError(193); }
  return nullptr;
}

bool release_resource_module(HMODULE module) {
  std::lock_guard<std::mutex> lock(resource_mutex);
  auto found = modules.find(module);
  if (found == modules.end()) return false;
  for (auto& entry : found->second->entries) resources.erase(&entry);
  modules.erase(found);
  return true;
}
}

extern "C" {
HRSRC WINAPI FindResourceExA(HINSTANCE module, LPCSTR type, LPCSTR name, WORD lang) {
  try {
    auto t = identifier(type), n = identifier(name);
    if (!t || !n) { SetLastError(87); return nullptr; }
    std::lock_guard<std::mutex> lock(resource_mutex);
    auto found = modules.find(module);
    if (found == modules.end()) { SetLastError(1812); return nullptr; }
    fl_port::PEResource* fallback = nullptr;
    bool has_type = false, has_name = false;
    for (auto& entry : found->second->entries) {
      if (!same_identifier(entry.type, *t)) continue;
      has_type = true;
      if (!same_identifier(entry.name, *n)) continue;
      has_name = true;
      if (entry.language == lang) return &entry;
      // The native UI language defaults to en-US. A neutral request first
      // prefers neutral, then en-US, then the first available language.
      if (!lang && (!fallback || entry.language == 0x409)) fallback = &entry;
    }
    if (fallback) return fallback;
    SetLastError(!has_type ? 1813 : !has_name ? 1814 : 1815);
  } catch (const std::bad_alloc&) { SetLastError(8); }
    catch (const std::exception&) { SetLastError(87); }
  return nullptr;
}
DWORD WINAPI SizeofResource(HINSTANCE module, HRSRC resource) {
  std::lock_guard<std::mutex> lock(resource_mutex);
  auto* entry = lookup(module, resource);
  if (!entry) { SetLastError(6); return 0; }
  return static_cast<DWORD>(entry->bytes.size());
}
HGLOBAL WINAPI LoadResource(HINSTANCE module, HRSRC resource) {
  std::lock_guard<std::mutex> lock(resource_mutex);
  if (!lookup(module, resource)) { SetLastError(6); return nullptr; }
  return resource;
}
LPVOID WINAPI LockResource(HGLOBAL resource) {
  std::lock_guard<std::mutex> lock(resource_mutex);
  auto found = resources.find(resource);
  if (found == resources.end()) { SetLastError(6); return nullptr; }
  const auto* entry = lookup(found->second, resource);
  return const_cast<std::byte*>(entry->bytes.data());
}
} // extern C
