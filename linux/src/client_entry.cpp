#include "linux_port/win32_compat.h"
#include <cstdio>
#include <cstring>
#include <string>

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int);

int main(int argc, char** argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--help")) {
        std::puts("Usage: freelancer [original game options]\n"
                  "       freelancer --version\n"
                  "\nNative Linux client. Game DATA is required for startup.\n"
                  "Resources are read as data; engine modules are native ELF libraries.");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--version")) {
        std::puts("Freelancer-Decomp native Linux i686 client");
        return 0;
    }
    // Preserve the existing retail command-line parser, which stores up to 16
    // tokens in a 512-byte buffer. Reject unrepresentable argv rather than
    // overflowing that buffer or silently passing different options.
    if (argc > 17) {
        std::fputs("freelancer: at most 16 game options are supported\n", stderr);
        return 2;
    }
    std::string command;
    for (int i = 1; i < argc; ++i) {
        if (std::strchr(argv[i], '"')) {
            std::fputs("freelancer: literal quotes are unsupported by the game option parser\n", stderr);
            return 2;
        }
        if (i > 1) command += ' ';
        const bool quoted = std::strpbrk(argv[i], " \t") != nullptr;
        if (quoted) command += '"';
        command += argv[i];
        if (quoted) command += '"';
    }
    if (command.size() >= 512) {
        std::fputs("freelancer: game options exceed the 511-byte command-line limit\n", stderr);
        return 2;
    }
    return WinMain(nullptr, nullptr, command.data(), 1);
}
