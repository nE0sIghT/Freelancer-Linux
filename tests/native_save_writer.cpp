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
    { std::ofstream previous(path, std::ios::binary); previous << "previous save"; }
    {
        SaveGame_Writer writer;
        if (!writer.Open(path.c_str())) return 2;
        std::ifstream previous(path, std::ios::binary);
        const std::string before((std::istreambuf_iterator<char>(previous)), {});
        if (before != "previous save") return 8;
        if (std::fwrite(expected.data(), 1, expected.size(), writer.GetFile()) != expected.size()) return 3;
        if (writer.HadWriteError()) return 4;
        writer.Close();
    }
    std::ifstream stream(path, std::ios::binary);
    const std::string data((std::istreambuf_iterator<char>(stream)), {});
    if (data.size() != expected.size() + 4 || data.substr(0, 4) != "FLS1") return 5;
    std::ifstream backup(path + ".bak", std::ios::binary);
    const std::string previous((std::istreambuf_iterator<char>(backup)), {});
    if (previous != "previous save") return 18;
    const char key[] = "Gene";
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const unsigned char mask = static_cast<unsigned char>((key[i % 4] + i) | 0x80);
        if ((static_cast<unsigned char>(data[i + 4]) ^ mask) !=
            static_cast<unsigned char>(expected[i])) return 6;
    }
    const std::string autosave = std::string(directory) + "/AutoSave.fl";
    { std::ofstream old(autosave, std::ios::binary); old << "old autosave"; }
    if (!Server_CopySaveAtomically(path.c_str(), autosave.c_str())) return 19;
    {
        std::ifstream copied(autosave, std::ios::binary);
        const std::string actual((std::istreambuf_iterator<char>(copied)), {});
        std::ifstream saved(autosave + ".bak", std::ios::binary);
        const std::string prior((std::istreambuf_iterator<char>(saved)), {});
        if (actual != data || prior != "old autosave") return 20;
    }
    if (Server_CopySaveAtomically("/no/such/save.fl", autosave.c_str())) return 21;
    if (Server_CopySaveAtomically(autosave.c_str(), autosave.c_str())) return 22;
    {
        std::ifstream copied(autosave, std::ios::binary);
        const std::string actual((std::istreambuf_iterator<char>(copied)), {});
        if (actual != data) return 23;
    }
    if (unlink((autosave + ".bak").c_str()) || unlink(autosave.c_str())) return 24;
    // A failed write must leave the last published file intact.
    {
        SaveGame_Writer writer;
        if (!writer.Open(path.c_str())) return 9;
        if (std::fputs("replacement", writer.GetFile()) < 0) return 10;
        if (close(fileno(writer.GetFile())) != 0) return 11;
        if (writer.CloseChecked()) return 12;
    }
    std::ifstream preserved(path, std::ios::binary);
    const std::string after((std::istreambuf_iterator<char>(preserved)), {});
    if (after != data) return 13;
    // Publication over a directory must fail and preserve that directory.
    {
        SaveGame_Writer writer;
        if (!writer.Open(directory)) return 14;
        if (std::fputs("replacement", writer.GetFile()) < 0) return 15;
        if (writer.CloseChecked()) return 16;
        if (access(directory, F_OK) != 0) return 17;
    }
    if (unlink((path + ".bak").c_str()) || unlink(path.c_str()) || rmdir(directory)) return 7;
    return 0;
}
