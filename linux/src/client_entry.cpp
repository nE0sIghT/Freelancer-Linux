#include "linux_port/win32_compat.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <cstdlib>
#include "linux_port/client_startup.h"
#include "linux_port/platform.h"

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int);

int main(int argc, char** argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--help")) {
        std::puts("Usage: freelancer [--data DIRECTORY] [--language en|ru] [game options]\n"
                  "       freelancer --check-data [--data DIRECTORY] [--language en|ru]\n"
                  "       freelancer --version\n"
                  "\nNative Linux client. Game DATA is required for startup.\n"
                  "DATA: --data, FREELANCER_DATA, configured INI, then XDG/system discovery.\n"
                  "FREELANCER_LOG_LEVEL: error, warn (default), info, debug, trace.\n"
                  "Resources are read as data; engine modules are native ELF libraries.");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--version")) {
        std::printf("Freelancer-Decomp native Linux %s client\n",
                    sizeof(void*) == 8 ? "amd64" : "i686");
        return 0;
    }
    std::vector<const char*> arguments;
    const char* dataOverride = nullptr;
    const char* language = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--data")) {
            if (++i == argc) {
                std::fputs("freelancer: --data requires a DATA directory\n", stderr);
                return 2;
            }
            dataOverride = argv[i];
        } else if (!std::strncmp(argv[i], "--data=", 7)) dataOverride = argv[i] + 7;
        else if (!std::strcmp(argv[i], "--language")) {
            if (++i == argc) {
                std::fputs("freelancer: --language requires en or ru\n", stderr);
                return 2;
            }
            language = argv[i];
        } else if (!std::strncmp(argv[i], "--language=", 11)) language = argv[i] + 11;
        else arguments.push_back(argv[i]);
    }
    if (language && setenv("FREELANCER_LANGUAGE", language, 1) != 0) {
        std::fputs("freelancer: cannot store language override\n", stderr);
        return 2;
    }
    if (!dataOverride) dataOverride = std::getenv("FREELANCER_DATA");
    if (dataOverride) {
        std::string error;
        if (!fl_port::prepare_client_data_override(dataOverride, error)) {
            std::fprintf(stderr, "freelancer: %s\n", error.c_str());
            return 2;
        }
    }
    // Preserve the existing retail command-line parser, which stores up to 16
    // tokens in a 512-byte buffer. Reject unrepresentable argv rather than
    // overflowing that buffer or silently passing different options.
    if (arguments.size() > 16) {
        std::fputs("freelancer: at most 16 game options are supported\n", stderr);
        return 2;
    }
    std::string command;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        if (std::strchr(arguments[i], '"')) {
            std::fputs("freelancer: literal quotes are unsupported by the game option parser\n", stderr);
            return 2;
        }
        if (i) command += ' ';
        const bool quoted = std::strpbrk(arguments[i], " \t") != nullptr;
        if (quoted) command += '"';
        command += arguments[i];
        if (quoted) command += '"';
    }
    if (command.size() >= 512) {
        std::fputs("freelancer: game options exceed the 511-byte command-line limit\n", stderr);
        return 2;
    }
    const char* dxvkLevel = "warn";
    switch (fl_port::minimum_log_level()) {
    case fl_port::LogLevel::Error: dxvkLevel = "error"; break;
    case fl_port::LogLevel::Warning: break;
    case fl_port::LogLevel::Info: dxvkLevel = "info"; break;
    case fl_port::LogLevel::Debug: dxvkLevel = "debug"; break;
    case fl_port::LogLevel::Trace: dxvkLevel = "trace"; break;
    }
    setenv("DXVK_LOG_LEVEL", dxvkLevel, 0);
    setenv("DXVK_LOG_PATH", "none", 0);
    return WinMain(nullptr, nullptr, command.data(), 1);
}
