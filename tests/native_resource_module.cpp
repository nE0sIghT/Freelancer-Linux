#include "linux_port/win32_user.h"
#include <cstdio>
#include <stdexcept>
#include <string>

static void check(bool value, const char* what) {
  if (!value) throw std::runtime_error(what);
}
int main(int argc, char** argv) try {
  check(argc == 2, "resource image argument");
  check(!LoadLibraryA(argv[1]), "PE image cannot load as ELF code");
  check(!LoadLibraryExA(argv[1], nullptr, 0x2000) && GetLastError() == 87,
        "unsupported flags rejected");
  check(!LoadLibraryExA(argv[1], reinterpret_cast<HANDLE>(1), 2) &&
        GetLastError() == 87, "reserved file rejected");
  auto first = LoadLibraryExA(argv[1], nullptr, LOAD_LIBRARY_AS_DATAFILE);
  auto second = LoadLibraryExA(argv[1], nullptr, LOAD_LIBRARY_AS_DATAFILE);
  check(first && second && first != second, "separate data-only mappings");
  check(!GetProcAddress(first, "DllMain") && GetLastError() == 6,
        "resource mapping cannot resolve executable symbols");
  auto resource = FindResourceExA(first, MAKEINTRESOURCEA(6), MAKEINTRESOURCEA(1), 0);
  check(resource != nullptr, "default English resource");
  check(FindResourceExA(first, "#6", "#1", 0x409) == resource,
        "decimal string identifiers");
  auto russian = FindResourceExA(first, MAKEINTRESOURCEA(6), MAKEINTRESOURCEA(1), 0x419);
  check(russian && russian != resource, "explicit Russian resource");
  check(!FindResourceExA(first, MAKEINTRESOURCEA(99), MAKEINTRESOURCEA(1), 0) &&
        GetLastError() == 1813, "missing type error");
  check(!FindResourceExA(first, MAKEINTRESOURCEA(6), MAKEINTRESOURCEA(2), 0x411) &&
        GetLastError() == 1815, "missing language error");
  check(!FindResourceExA(first, MAKEINTRESOURCEA(6), MAKEINTRESOURCEA(77), 0) &&
        GetLastError() == 1814, "missing name error");
  check(!FindResourceExA(first, "#invalid", "#1", 0) &&
        GetLastError() == 87, "malformed decimal identifier");
  auto named = FindResourceExA(first, MAKEINTRESOURCEA(10), "NAMEDPAYLOAD", 0x409);
  check(named && SizeofResource(first, named) == 4, "named resource length");
  check(FindResourceExA(first, MAKEINTRESOURCEA(10), "NamedPayload", 0x409) == named,
        "case-insensitive named resource");
  auto loaded = LoadResource(first, named);
  auto* bytes = static_cast<const unsigned char*>(LockResource(loaded));
  check(bytes && bytes[0] == 0x34 && bytes[1] == 0x12 &&
        bytes[2] == 0xcd && bytes[3] == 0xab, "owned resource bytes");
  check(!LoadResource(second, named) && GetLastError() == 6,
        "cross-module resource handle rejected");
  check(SizeofResource(second, named) == 0 && GetLastError() == 6,
        "cross-module resource size rejected");
  check(FreeLibrary(first), "release first mapping");
  check(!LockResource(loaded) && GetLastError() == 6, "unloaded data handle rejected");
  check(!FreeLibrary(first) && GetLastError() == 6, "double module release rejected");
  auto other = FindResourceExA(second, MAKEINTRESOURCEA(10), "NAMEDPAYLOAD", 0);
  check(other && LockResource(LoadResource(second, other)), "other mapping stays alive");
  check(FreeLibrary(second), "release second mapping");
  check(!FreeLibrary(reinterpret_cast<HMODULE>(0x1234)) && GetLastError() == 6,
        "foreign module handle rejected without dlclose");
  std::puts("Resource modules: data-only loading, language, ownership and unload OK");
  return 0;
} catch (const std::exception& e) {
  std::fprintf(stderr, "Resource modules: %s\n", e.what());
  return 1;
}
