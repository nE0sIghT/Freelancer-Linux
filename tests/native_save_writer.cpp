#include "server_savefile.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>

int main()
{
    char directory[] = "/tmp/freelancer-save-test-XXXXXX";
    if (!mkdtemp(directory)) return 1;
    const std::string path = std::string(directory) + "/character.fl";
    const std::string expected = "[Player]\nname = Trent\n";
    {
        SaveGame_Writer writer;
        if (!writer.Open(path.c_str())) return 2;
        if (std::fwrite(expected.data(), 1, expected.size(), writer.GetFile()) != expected.size()) return 3;
        if (writer.HadWriteError()) return 4;
        writer.Close();
    }
    std::ifstream stream(path, std::ios::binary);
    const std::string data((std::istreambuf_iterator<char>(stream)), {});
    if (data.size() != expected.size() + 4 || data.substr(0, 4) != "FLS1") return 5;
    const char key[] = "Gene";
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const unsigned char mask = static_cast<unsigned char>((key[i % 4] + i) | 0x80);
        if ((static_cast<unsigned char>(data[i + 4]) ^ mask) !=
            static_cast<unsigned char>(expected[i])) return 6;
    }
    if (unlink(path.c_str()) || rmdir(directory)) return 7;
    return 0;
}
