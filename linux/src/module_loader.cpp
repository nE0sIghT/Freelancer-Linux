#include "linux_port/module_loader.h"

#include "linux_port/path_util.h"
#include "linux_port/resource_module.h"

#include <cctype>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <unordered_map>

#if !defined(_WIN32)
#include <dlfcn.h>
#if defined(__linux__)
#include <link.h>
#endif
#endif

namespace fl_port {
namespace {
#if !defined(_WIN32)
thread_local std::string g_last_loader_error;
struct LoadedModule { unsigned references; void (*shutdown)(); std::filesystem::path path; };
std::recursive_mutex loader_mutex;
std::unordered_map<void*, LoadedModule> loaded_modules;

std::filesystem::path executable_path() {
  std::error_code error;
  return std::filesystem::read_symlink("/proc/self/exe", error);
}

void* process_module() {
  // A borrowed process handle remains valid after temporary LoadLibrary references.
  static void* handle = dlopen(nullptr, RTLD_NOW | RTLD_LOCAL);
  return handle;
}

bool is_executable(const std::filesystem::path& path) {
  std::error_code error;
  return std::filesystem::equivalent(path, executable_path(), error) && !error;
}

std::filesystem::path loaded_path(void* handle, const std::filesystem::path& requested) {
  auto path = requested;
#if defined(__linux__)
  link_map* mapping = nullptr;
  if (dlinfo(handle, RTLD_DI_LINKMAP, &mapping) == 0 && mapping && mapping->l_name[0])
    path = mapping->l_name;
#endif
  std::error_code error;
  const auto canonical = std::filesystem::canonical(path, error);
  if (!error) return canonical;
  return std::filesystem::absolute(path);
}

void* owned_symbol(void* handle, const char* name) {
  void* symbol = dlsym(handle, name);
#if defined(__linux__)
  link_map* mapping = nullptr;
  Dl_info owner{};
  // dlsym searches dependencies too. Match only exports of the selected module.
  if (!symbol || dlinfo(handle, RTLD_DI_LINKMAP, &mapping) != 0 || !mapping ||
      dladdr(symbol, &owner) == 0 ||
      owner.dli_fbase != reinterpret_cast<void*>(mapping->l_addr))
    return nullptr;
#endif
  return symbol;
}
#endif

std::string ascii_lower_copy(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
} // namespace

std::optional<std::filesystem::path> resolve_module_path(
    std::string_view requested_name,
    const std::filesystem::path& search_dir) {
  // Skeleton policy:
  // 1) Try requested name as-is (normalized/case-insensitively resolved).
  // 2) Try Linux-mapped candidates:
  //    - if ".dll": <dir>/lib<stem>.so
  //    - if no extension: <dir>/<name>.so and <dir>/lib<name>.so
  // Actual DACOM-compatible search semantics (DllPath, order, registration side
  // effects) will be implemented during module bring-up.
  if (auto direct = resolve_path_case_insensitive(search_dir, requested_name)) {
    return direct;
  }

  const std::filesystem::path req(requested_name);
  const std::filesystem::path parent = req.parent_path();
  const std::string ext = ascii_lower_copy(req.extension().string());
  const std::string stem = req.stem().string();

  auto try_candidate = [&](const std::filesystem::path& candidate) -> std::optional<std::filesystem::path> {
    if (auto r = resolve_path_case_insensitive(search_dir, candidate.string())) return r;
    return std::nullopt;
  };

  if (ext == ".dll") {
    if (!stem.empty()) {
      const auto c = parent / ("lib" + stem + ".so");
      if (auto r = try_candidate(c)) return r;
    }
  } else if (ext.empty()) {
    const std::string name = req.filename().string();
    if (!name.empty()) {
      if (auto r = try_candidate(parent / (name + ".so"))) return r;
      if (auto r = try_candidate(parent / ("lib" + name + ".so"))) return r;
    }
  } else if (ext == ".so") {
    // Some callers may pass a plain .so name; if a "lib" prefixed variant exists
    // in the search dir, accept it.
    if (!stem.empty() && stem.rfind("lib", 0) != 0) {
      if (auto r = try_candidate(parent / ("lib" + req.filename().string()))) return r;
    }
  }

  return std::nullopt;
}

std::optional<ModuleHandle> load_module(const std::filesystem::path& path) {
  return load_module(path, {});
}

std::optional<ModuleHandle> load_module(
    const std::filesystem::path& path, std::initializer_list<const char*> required_exports) {
#if defined(_WIN32)
  (void)path;
  (void)required_exports;
  return std::nullopt;
#else
  std::lock_guard<std::recursive_mutex> lock(loader_mutex);
  dlerror();
  const bool main_program = is_executable(path);
  void* handle = dlopen(main_program ? nullptr : path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!handle) {
    const char* err = dlerror();
    g_last_loader_error = err ? std::string(err) : "unknown dlopen failure";
    return std::nullopt;
  }
  for (const char* name : required_exports) {
    if (!owned_symbol(handle, name)) {
      dlclose(handle);
      g_last_loader_error = "missing module export " + std::string(name) + ": " + path.string();
      return std::nullopt;
    }
  }
  auto it = loaded_modules.find(handle);
  if (it != loaded_modules.end()) ++it->second.references;
  else {
    // dlsym on the process searches its dependencies too. Their module hooks
    // belong to those DSOs and must not be invoked as executable entry points.
    const auto initialize = main_program ? nullptr :
      reinterpret_cast<int (*)(void*)>(owned_symbol(handle, "FL_ModuleInitialize"));
    const auto shutdown = main_program ? nullptr :
      reinterpret_cast<void (*)()>(owned_symbol(handle, "FL_ModuleShutdown"));
    loaded_modules.emplace(handle, LoadedModule{1, shutdown,
      main_program ? executable_path() : loaded_path(handle, path)});
    if (initialize && !initialize(handle)) {
      loaded_modules.erase(handle);
      dlclose(handle);
      g_last_loader_error = "native module initialization failed: " + path.string();
      return std::nullopt;
    }
  }
  g_last_loader_error.clear();
  ModuleHandle out;
  out.native = handle;
  out.path = path;
  return out;
#endif
}

void* get_module_symbol(const ModuleHandle& module, const char* symbol_name) {
#if defined(_WIN32)
  (void)module; (void)symbol_name;
  return nullptr;
#else
  if (!module.native || !symbol_name) return nullptr;
  dlerror();
  void* sym = dlsym(module.native, symbol_name);
  const char* err = dlerror();
  if (err) g_last_loader_error = err;
  return sym;
#endif
}

void unload_module(ModuleHandle& module) {
#if defined(_WIN32)
  module.native = nullptr;
  module.path.clear();
#else
  if (module.native) {
    std::lock_guard<std::recursive_mutex> lock(loader_mutex);
    const auto it = loaded_modules.find(module.native);
    if (it == loaded_modules.end()) {
      module.native = nullptr;
      module.path.clear();
      return;
    }
    if (--it->second.references == 0) {
      const auto shutdown = it->second.shutdown;
      loaded_modules.erase(it);
      if (shutdown) shutdown();
    }
    dlclose(module.native);
  }
  module.native = nullptr;
  module.path.clear();
#endif
}

std::string module_loader_last_error() {
#if defined(_WIN32)
  return "module loading not implemented for Windows in linux_port skeleton";
#else
  return g_last_loader_error;
#endif
}

} // namespace fl_port

HMODULE LoadLibraryA(const char* requested)
{
  if (!requested) { SetLastError(87); return nullptr; }
  const auto resolved = fl_port::resolve_module_path(requested, std::filesystem::current_path());
  auto module = fl_port::load_module(resolved ? *resolved : std::filesystem::path(requested));
  if (!module) { SetLastError(126); return nullptr; }
  return module->native;
}

DWORD GetModuleFileNameA(HMODULE handle, char* output, DWORD capacity)
{
  if (!output || !capacity) { SetLastError(87); return 0; }
  std::lock_guard<std::recursive_mutex> lock(fl_port::loader_mutex);
  std::filesystem::path path;
  if (!handle || handle == fl_port::process_module()) path = fl_port::executable_path();
  else {
    const auto found = fl_port::loaded_modules.find(handle);
    if (found != fl_port::loaded_modules.end()) path = found->second.path;
  }
  if (path.empty()) { output[0] = 0; SetLastError(6); return 0; }
  const auto text = path.string();
  const auto count = std::min(text.size(), static_cast<std::size_t>(capacity - 1));
  std::memcpy(output, text.data(), count);
  output[count] = 0;
  if (text.size() >= capacity) { SetLastError(122); return capacity; }
  return static_cast<DWORD>(count);
}

HMODULE GetModuleHandleA(const char* requested)
{
  std::lock_guard<std::recursive_mutex> lock(fl_port::loader_mutex);
  if (!requested) return fl_port::process_module();
  const std::filesystem::path request(fl_port::normalize_path_separators(requested));
  if (request.has_parent_path()) {
    if (fl_port::is_executable(request)) return fl_port::process_module();
    const auto resolved = fl_port::resolve_module_path(request.string(), std::filesystem::current_path());
    if (resolved) {
      for (const auto& [handle, module] : fl_port::loaded_modules) {
        std::error_code error;
        if (std::filesystem::equivalent(*resolved, module.path, error) && !error) return handle;
      }
    }
  } else {
    const auto name = fl_port::ascii_lower_copy(request.filename().string());
    auto native_name = name;
    if (fl_port::ascii_lower_copy(request.extension().string()) == ".dll")
      native_name = "lib" + fl_port::ascii_lower_copy(request.stem().string()) + ".so";
    if (!name.empty() && name == fl_port::ascii_lower_copy(fl_port::executable_path().filename().string()))
      return fl_port::process_module();
    for (const auto& [handle, module] : fl_port::loaded_modules) {
      const auto filename = fl_port::ascii_lower_copy(module.path.filename().string());
      if (filename == name || filename == native_name) return handle;
    }
  }
  SetLastError(126);
  return nullptr;
}

BOOL FreeLibrary(HMODULE handle)
{
  if (!handle) { SetLastError(6); return FALSE; }
  if (fl_port::release_resource_module(handle)) return TRUE;
  std::lock_guard<std::recursive_mutex> lock(fl_port::loader_mutex);
  if (fl_port::loaded_modules.find(handle) == fl_port::loaded_modules.end()) {
    SetLastError(6);
    return FALSE;
  }
  fl_port::ModuleHandle module;
  module.native = handle;
  fl_port::unload_module(module);
  return TRUE;
}

FARPROC GetProcAddress(HMODULE handle, const char* name) {
  std::lock_guard<std::recursive_mutex> lock(fl_port::loader_mutex);
  if (!handle || reinterpret_cast<std::uintptr_t>(name) <= 0xffff ||
      (handle != fl_port::process_module() &&
       fl_port::loaded_modules.find(handle) == fl_port::loaded_modules.end())) {
    SetLastError(6);
    return nullptr;
  }
  fl_port::ModuleHandle module;
  module.native = handle;
  auto result = fl_port::get_module_symbol(module, name);
  if (!result) SetLastError(127);
  return reinterpret_cast<FARPROC>(result);
}
