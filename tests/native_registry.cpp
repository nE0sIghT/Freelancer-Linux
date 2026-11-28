#include "linux_port/win32_registry.h"
#include "linux_port/win32_user.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace {
int failures = 0;
void check(bool value, const char* name) {
    std::printf("%s %s\n", value ? "OK" : "FAIL", name);
    if (!value) ++failures;
}
}
int main() {
    char directory[] = "/tmp/fl-registry-XXXXXX";
    if (!mkdtemp(directory) || setenv("XDG_CONFIG_HOME", directory, 1)) return 2;
    HKEY key = reinterpret_cast<HKEY>(1);
    check(RegOpenKeyExA(HKEY_CURRENT_USER, "Missing", 0, 0, &key) == ERROR_FILE_NOT_FOUND &&
          key == nullptr, "missing open fails and clears handle");
    check(!std::filesystem::exists(std::string(directory) + "/freelancer/registry.ini"),
          "open does not create storage");
    DWORD disposition = 0;
    check(RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\Freelancer\\Empty", 0, nullptr,
          0, 0, nullptr, &key, &disposition) == ERROR_SUCCESS && key && disposition == 1,
          "create empty nested key");
    check(RegCloseKey(key) == ERROR_SUCCESS, "close created key");
    key = nullptr;
    check(RegOpenKeyExA(HKEY_CURRENT_USER, "software\\FREELANCER\\empty", 0, 0, &key) ==
          ERROR_SUCCESS && key, "reopen empty key case insensitively");
    RegCloseKey(key);
    check(RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\Freelancer\\Empty", 0, nullptr,
          0, 0, nullptr, &key, &disposition) == ERROR_SUCCESS && disposition == 2,
          "create reports existing key");
    DWORD value = 42;
    check(RegSetValueExA(key, "answer", 0, REG_DWORD,
          reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS,
          "persist value in created key");
    RegCloseKey(key);
    check(RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Freelancer", 0, 0, &key) ==
          ERROR_SUCCESS, "implicit ancestor exists");
    HKEY absent = reinterpret_cast<HKEY>(1);
    check(RegOpenKeyExA(key, "MP\\Logins\\Login1", 0, 0, &absent) == ERROR_FILE_NOT_FOUND &&
          absent == nullptr, "login history terminates at absent record");
    check(RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\Freelancer") == ERROR_ACCESS_DENIED,
          "delete refuses a key with children");
    check(RegDeleteKeyA(key, "eMPTY") == ERROR_SUCCESS, "delete a leaf key by name");
    check(RegDeleteKeyA(key, "Empty") == ERROR_FILE_NOT_FOUND,
          "login history deletion terminates at absent record");
    check(RegOpenKeyExA(key, "Empty", 0, 0, &absent) == ERROR_FILE_NOT_FOUND,
          "deleted key and its values are no longer visible");
    RegCloseKey(key);
    check(RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Free", 0, 0, &absent) ==
          ERROR_FILE_NOT_FOUND, "sibling prefix is not ancestor");
    // Legacy registry.ini files have value sections without empty-key markers.
    {
        std::ofstream legacy(std::string(directory) + "/freelancer/registry.ini", std::ios::app);
        legacy << "\n[HKCU/Legacy/Child]\nvalue=dword:17\n";
    }
    check(RegOpenKeyExA(HKEY_CURRENT_USER, "Legacy", 0, 0, &key) == ERROR_SUCCESS,
          "legacy value section implies parent key");
    RegCloseKey(key);
    std::filesystem::remove_all(directory);
    return failures ? 1 : 0;
}
