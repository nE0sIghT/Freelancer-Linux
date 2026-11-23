#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc,char** argv) {
    if (argc==5 && std::strcmp(argv[1],"--dialog")==0) {
        const auto flags=static_cast<unsigned>(std::strtoul(argv[2],nullptr,0));
        const int expected=std::atoi(argv[3]);
        const bool wide=std::strcmp(argv[4],"wide")==0;
        const int result=wide ? MessageBoxW(nullptr,L"Wide Ω 🚀 text",L"Native dialog contract Ω🚀",flags)
            : MessageBoxA(nullptr,"ANSI caf\xe9 text","Native dialog contract caf\xe9",flags);
        std::printf("DIALOG_RESULT %d\n",result);
        return result==expected ? 0 : 1;
    }
    unsigned failures=0;
    auto check=[&](bool value,const char* name) {
        std::printf("%s %s\n",value ? "OK" : "FAIL",name);failures+=!value;
    };
    SetLastError(0);
    check(MessageBoxA(nullptr,"text","title",15)==0 && GetLastError()==87,
          "invalid button group fails without choosing OK");
    SetLastError(0);
    check(MessageBoxW(nullptr,L"text",L"title",0x300)==0 && GetLastError()==87,
          "default button must exist in chosen group");
    SetLastError(0);
    check(MessageBoxW(reinterpret_cast<HWND>(0x1234),L"text",L"title",0)==0 &&
          GetLastError()==1400,"invalid owner fails instead of showing unowned dialog");
    SetLastError(0);
    check(MessageBoxA(nullptr,"text","title",0x200000)==0 && GetLastError()==50,
          "unsupported service notification fails explicitly");
    return failures ? 1 : 0;
}
