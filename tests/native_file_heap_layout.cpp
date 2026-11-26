#include "common_misc.h"

#include <cstddef>
#include <cstdio>
#include <cstring>

namespace {

int failures;

#define CHECK(value) do { if (!(value)) {                                  \
  std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #value);       \
  ++failures;                                                               \
} } while (false)

constexpr std::size_t kFileSize = sizeof(void*) == 4 ? 0x8C : 0x90;
constexpr std::size_t kHandleOffset = 0x80;
constexpr std::size_t kOffsetOffset = sizeof(void*) == 4 ? 0x84 : 0x88;
constexpr std::size_t kLengthOffset = sizeof(void*) == 4 ? 0x88 : 0x8C;
constexpr std::size_t kHeapSize = sizeof(void*) == 4 ? 0x10 : 0x18;

struct HeapMirror {
  unsigned element_size;
  void* free_list;
  int max_free_count;
  int current_free_count;
};

static_assert(sizeof(File) == kFileSize);
static_assert(offsetof(File, Handle) == kHandleOffset);
static_assert(offsetof(File, Offset) == kOffsetOffset);
static_assert(offsetof(File, Length) == kLengthOffset);
static_assert(sizeof(Heap) == kHeapSize);
static_assert(sizeof(HeapMirror) == kHeapSize);

void check_heap() {
  Heap pool(0x20, -1);
  void* first = pool.Malloc();
  void* second = pool.Malloc();
  CHECK(first != nullptr);
  CHECK(second != nullptr);
  CHECK(first != second);
  pool.Free(first);
  pool.Free(second);
  CHECK(*reinterpret_cast<void**>(second) == first);
  void* popped_second = pool.Malloc();
  void* popped_first = pool.Malloc();
  CHECK(popped_second == second);
  CHECK(popped_first == first);
  pool.Free(popped_first);
  pool.Free(popped_second);
  pool.Shrink();
}

void check_file() {
  constexpr char path[] = "native-file-heap-layout.tmp";
  {
    std::FILE* out = std::fopen(path, "wb");
    CHECK(out != nullptr);
    constexpr char contents[] = "alpha\r\nbeta\nXYZ";
    if (out) {
      CHECK(std::fwrite(contents, 1, sizeof(contents) - 1, out) ==
            sizeof(contents) - 1);
      std::fclose(out);
    }
  }

  File file;
  CHECK(file.Handle == nullptr);
  CHECK(file.open(path));
  CHECK(file.Length == 15);
  char line[16] = {};
  CHECK(file.read_line(line, sizeof(line)) == 6);
  CHECK(std::strcmp(line, "alpha") == 0);
  CHECK(file.tell() == 7);
  char tail[4] = {};
  CHECK(file.read(tail, 12, 3) == 3);
  CHECK(std::memcmp(tail, "XYZ", 3) == 0);
  CHECK(file.seek(-1) == 12);

  File alias;
  alias = file;
  CHECK(alias.Handle == file.Handle);
  file.close();
  alias.Handle = nullptr; // retail assignment aliases FILE*; close it once.
  std::remove(path);
}

} // namespace

int main() {
  CHECK(sizeof(File) == kFileSize);
  CHECK(sizeof(Heap) == kHeapSize);
  check_heap();
  check_file();
  if (failures) return 1;
  std::puts("native_file_heap_layout: PASS");
  return 0;
}
