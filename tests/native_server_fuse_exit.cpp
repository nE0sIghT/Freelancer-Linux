#include "common_fuses.h"

#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <map>

class ServerFuse;

namespace {
using FuseMap = std::map<unsigned, ServerFuse*>;
FuseMap& (*get_fuses)();
void (*clear_fuses)();

void teardown() {
  if (get_fuses().size() != 1) std::abort();
  clear_fuses();
  if (!get_fuses().empty()) std::abort();
  clear_fuses();
}
}

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  void* server = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!server) {
    std::fprintf(stderr, "%s\n", dlerror());
    return 2;
  }
  // Exercise a load/close cycle before registering the client teardown.
  // The second load models the client loading the server for a game.
  if (dlclose(server) != 0 || std::atexit(teardown) != 0) return 2;
  server = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!server) std::_Exit(2);
  get_fuses = reinterpret_cast<FuseMap& (*)()>(dlsym(server, "_ZN12ServerFuseDB3GetEv"));
  clear_fuses = reinterpret_cast<void (*)()>(dlsym(server, "_ZN12ServerFuseDB5ClearEv"));
  auto load = reinterpret_cast<void (*)()>(dlsym(server, "_ZN12ServerFuseDB7LoadAllEv"));
  if (!get_fuses || !clear_fuses || !load || !get_fuses().empty()) std::_Exit(2);
  FuseDB::AddFuseINIFile(argv[2]);
  load();
  if (get_fuses().size() != 1) std::_Exit(2);
  return 0;
}
