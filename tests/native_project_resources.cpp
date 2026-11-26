#include "ids_strings.h"
#include "linux_port/pe_resources.h"
#include "linux_port/resource_module.h"

#include <cstdio>
#include <stdexcept>
#include <string>

static void check(bool value, const char* what) {
  if (!value) throw std::runtime_error(what);
}

int main(int argc, char** argv) try {
  check(argc == 4, "DATA path, source fixture and pack arguments");
  const auto source = fl_port::read_pe_resources(argv[2]);
  const auto pack = fl_port::read_resource_pack(argv[3]);
  check(source.size() == 7 && pack.size() == source.size(), "resource count");
  for (std::size_t i = 0; i < source.size(); ++i) {
    const auto& a = source[i];
    const auto& b = pack[i];
    check(a.type == b.type && a.name == b.name && a.language == b.language &&
              a.codepage == b.codepage && a.bytes == b.bytes,
          "pack preserves resource metadata and payload");
  }
  check(!fl_port::load_game_resource_module(argv[1], "missing.dll") && GetLastError() == 2,
        "missing pack error");
  const auto module = fl_port::load_game_resource_module(argv[1], "resource-fixture.dll");
  check(module != nullptr, "load installed pack independent of filename case");
  auto base = RegisterIdsResourceModule(module);
  wchar_t result[32];
  check(GetIdsStringW(base | 1, result, 32) == 5 && std::wstring(result) == L"Alpha",
        "client string lookup from installation pack");
  check(FreeLibrary(module), "release installation pack handle");
  return 0;
} catch (const std::exception& error) {
  std::fprintf(stderr, "Installation resources: %s\n", error.what());
  return 1;
}
