#include "ids_strings.h"
#include "linux_port/pe_resources.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

static void check(bool value, const char* what) {
  if (!value) throw std::runtime_error(what);
}
int main(int argc, char** argv) try {
  check(argc == 3, "resource directory and raw infocard source arguments");
  std::filesystem::path directory(argv[1]);
  for (const char* name : {"resources", "NameResources", "InfoCards", "MiscText",
      "MiscTextInfo2", "EquipResources", "OfferBribeResources", "serverresources"}) {
    auto entries = fl_port::read_pe_resources(directory / (std::string(name) + ".dll"));
    check(!entries.empty(), "generated project resource tree is empty");
    std::printf("%s: %zu resource leaves\n", name, entries.size());
  }
  auto core = LoadLibraryExA((directory / "resources.dll").c_str(), nullptr, 2);
  auto names = LoadLibraryExA((directory / "NameResources.dll").c_str(), nullptr, 2);
  auto cards = LoadLibraryExA((directory / "InfoCards.dll").c_str(), nullptr, 2);
  check(core && names && cards, "load generated resources as data");
  auto cb = RegisterIdsResourceModule(core);
  auto nb = RegisterIdsResourceModule(names);
  auto ib = RegisterIdsResourceModule(cards);
  wchar_t text[256];
  check(GetIdsStringW(cb, text, 256) == 14 && std::wstring(text) == L"Object Unknown",
        "actual client initial unknown-object string");
  check(GetIdsStringW(nb | 1, text, 256) == 8 && std::wstring(text) == L"New York",
        "actual client system name");
  check(GetIdsStringW(nb | 17, text, 256) == 0, "actual sparse system-name ID");
  auto info = FindResourceExA(cards, MAKEINTRESOURCEA(23), MAKEINTRESOURCEA(3), 0);
  check(info != nullptr, "actual infocard resource");
  auto* data = static_cast<const char*>(LockResource(LoadResource(cards, info)));
  auto size = SizeofResource(cards, info);
  std::ifstream f(argv[2], std::ios::binary);
  check(f.is_open(), "infocard source file");
  std::string expected{std::istreambuf_iterator<char>(f), {}};
  check(data && std::string(data, size) == expected, "RC preserves exact infocard source bytes");
  check(GetIdsStringWWithRawFallback(ib | 3, text, 256) != 0 && text[0] == L'<',
        "actual client infocard UTF16 boundary");
  check(FreeLibrary(cards) && FreeLibrary(names) && FreeLibrary(core), "resource cleanup");
  return 0;
} catch (const std::exception& e) {
  std::fprintf(stderr, "Project resources: %s\n", e.what());
  return 1;
}
