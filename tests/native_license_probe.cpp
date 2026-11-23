#include "linux_port/client_license.h"
#include <cstdio>
int main(int argc,char** argv) {
    if (argc!=2) return 3;
    std::string error;
    const auto decision=fl_port::accept_client_license(argv[1],error);
    std::printf("LICENSE_DECISION %d %s\n",static_cast<int>(decision),error.c_str());
    return static_cast<int>(decision);
}
