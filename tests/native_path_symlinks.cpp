#include "linux_port/path_util.h"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <unistd.h>
int main() {
    char name[]="/tmp/fl-symlink-XXXXXX";
    if (!mkdtemp(name)) return 2;
    const std::filesystem::path root(name);
    std::filesystem::create_directories(root/"Actual/Target");
    std::filesystem::create_directories(root/"Actual/Folder");
    std::filesystem::create_directories(root/"Folder");
    std::ofstream(root/"Actual/Folder/Real.txt") << "real";
    std::ofstream(root/"Folder/Wrong.txt") << "wrong";
    std::filesystem::create_directory_symlink(root/"Actual/Target",root/"Link");
    auto exact=fl_port::resolve_path_case_insensitive(root,"Link/../Folder/Real.txt");
    const bool first=exact && std::filesystem::exists(*exact) && std::filesystem::equivalent(*exact,root/"Actual/Folder/Real.txt");
    auto folded=fl_port::resolve_path_case_insensitive(root,"link/../folder/real.TXT");
    const bool second=folded && std::filesystem::exists(*folded) && std::filesystem::equivalent(*folded,root/"Actual/Folder/Real.txt");
    auto negative=fl_port::resolve_path_case_insensitive(root,"Folder/real.txt");
    const bool third=!negative;
    std::printf("exact=%d folded=%d distinct-cache=%d\n",first,second,third);
    std::filesystem::remove_all(root);
    return first && second && third ? 0 : 1;
}
