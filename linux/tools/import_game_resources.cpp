#include "linux_port/pe_resources.h"

#include <cstdio>
#include <stdexcept>

int main(int argc, char** argv) try {
  if (argc != 3) {
    std::fprintf(stderr, "Usage: import-game-resources INPUT.dll OUTPUT.flres\n");
    return 2;
  }
  const auto entries = fl_port::read_pe_resources(argv[1]);
  if (entries.empty()) throw std::runtime_error("Input has no resources");
  fl_port::write_resource_pack(argv[2], entries);
  std::printf("%s: %zu resource entries\n", argv[2], entries.size());
  return 0;
} catch (const std::exception& error) {
  std::fprintf(stderr, "Resource import: %s\n", error.what());
  return 1;
}
