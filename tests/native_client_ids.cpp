#include "ids_strings.h"
#include <cstdio>
#include <stdexcept>
#include <string>

static void check(bool value, const char* what) {
  if (!value) throw std::runtime_error(what);
}
int main(int argc, char** argv) try {
  check(argc == 2, "resource image argument");
  auto module = LoadLibraryExA(argv[1], nullptr, LOAD_LIBRARY_AS_DATAFILE);
  check(module != nullptr, "load actual resource module");
  auto base = RegisterIdsResourceModule(module);
  auto hole = RegisterIdsResourceModule(nullptr);
  auto third = RegisterIdsResourceModule(module);
  check(base == 0 && hole == 0x10000 && third == 0x20000, "stable sparse module indices");
  wchar_t out[128];
  check(GetIdsResourceModule(third | 1) == module, "high word selects module");
  check(GetIdsStringW(1, out, 128) == 5 && std::wstring(out) == L"Alpha", "string table lookup");
  check(GetIdsStringW(19, out, 128) == 8 && std::wstring(out) == L"Sparse Ω", "UTF16 to native wide");
  check(GetIdsStringW(4095, out, 128) == 6 && std::wstring(out) == L"Last 🚀", "surrogate pair decoding");
  check(GetIdsStringW(4095, nullptr, 0) == 6, "query native character count");
  check(GetIdsStringW(third | 19, out, 128) == 8 && std::wstring(out) == L"Sparse Ω", "module base lookup");
  check(GetIdsStringW(1, out, 3) == 2 && std::wstring(out) == L"Al", "bounded destination");
  out[0] = L'!';
  check(GetIdsStringW(1, out, 0) == 0 && out[0] == L'!', "zero capacity untouched");
  check(GetIdsStringW(2, out, 128) == 0 && out[0] == 0, "empty sparse string");
  check(GetIdsStringW(hole | 1, out, 128) == 0 && out[0] == 0, "null module preserves index hole");
  check(GetIdsStringW(0x90001, out, 128) == 0 && out[0] == 0, "out of range module");
  check(GetIdsStringW(15952, out, 128) == 0 && out[0] == 0, "malformed string length rejected");
  check(GetIdsStringWWithRawFallback(77, out, 128) == 25 &&
        std::wstring(out) == L"<RDL><TEXT>Ω</TEXT></RDL>", "raw infocard skips UTF16 BOM");
  check(GetIdsStringWWithRawFallback(77, out, 5) == 4 &&
        std::wstring(out) == L"<RDL", "bounded raw infocard copy");
  check(GetIdsStringWWithRawFallback(99, out, 128) == 0 && out[0] == 0, "missing raw resource");
  char ansi[32];
  check(GetIdsStringA(1, ansi, 32) == 5 && std::string(ansi) == "Alpha", "ANSI result length");
  check(GetIdsStringA(1, nullptr, 0) == 6, "ANSI query includes terminator");
  check(GetIdsStringA(1, ansi, 5) == 0 && ansi[0] == 0, "insufficient ANSI capacity");
  check(GetIdsStringA(4095, ansi, 32) == 6 && std::string(ansi) == "Last ?", "ANSI unrepresentable scalar");
  check(FreeLibrary(module), "resource module release");
  check(GetIdsStringW(1, out, 128) == 0 && out[0] == 0, "stale registered module lookup");
  std::puts("Client IDS: actual lookups, UTF16/native boundaries, infocards and ANSI OK");
  return 0;
} catch (const std::exception& e) {
  std::fprintf(stderr, "Client IDS: %s\n", e.what());
  return 1;
}
