#include "linux_port/win32_compat.h"
#include "linux_port/client_license.h"
#include "linux_port/xdg_config.h"
#include "md5hash.h"
#include <cerrno>
#include <codecvt>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <locale>
#include <vector>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
namespace fl_port {
namespace {
struct Descriptor {
    int value=-1;
    ~Descriptor() { if (value>=0) close(value); }
};
}
LicenseDecision accept_client_license(const std::filesystem::path& document,std::string& error) {
    error.clear();
    std::ifstream input(document,std::ios::binary);
    if (!input) { error="cannot open native license text: "+document.string();return LicenseDecision::Error; }
    const std::string text{std::istreambuf_iterator<char>(input),{}};
    if (input.bad() || text.empty() || text.find('\0')!=std::string::npos) {
        error="native license text is empty or unreadable";return LicenseDecision::Error;
    }
    try {
        std::wstring_convert<std::codecvt_utf8<wchar_t>> decoder;
        const auto wide=decoder.from_bytes(text);
        for (const auto scalar:wide) if (scalar>=0xd800 && scalar<=0xdfff) {
            error="native license text contains invalid Unicode";return LicenseDecision::Error;
        }
    } catch (const std::range_error&) {
        error="native license text is not UTF-8";return LicenseDecision::Error;
    }
    MD5Hash hash;
    if (!hash.AddData(const_cast<char*>(text.data()),text.size()) || !hash.CalcValue()) {
        error="cannot identify native license document";return LicenseDecision::Error;
    }
    const std::string identity=hash.AsString();
    XdgConfig profile;
    std::string accepted;
    if (profile.read_key("license.ini","Freelancer","accepted-text",accepted) && accepted==identity)
        return LicenseDecision::Accepted;

    // A private anonymous snapshot keeps the displayed bytes identical to the
    // hashed bytes. It leaves no temporary pathname after cancellation/crash.
    Descriptor snapshot{memfd_create("freelancer-license",0)};
    if (snapshot.value<0) { error="cannot create license text snapshot";return LicenseDecision::Error; }
    std::size_t written=0;
    while (written<text.size()) {
        const auto count=write(snapshot.value,text.data()+written,text.size()-written);
        if (count<0 && errno==EINTR) continue;
        if (count<=0) { error="cannot write license text snapshot";return LicenseDecision::Error; }
        written+=static_cast<std::size_t>(count);
    }
    if (lseek(snapshot.value,0,SEEK_SET)<0) { error="cannot rewind license text snapshot";return LicenseDecision::Error; }
    const std::string filename="--filename=/proc/self/fd/"+std::to_string(snapshot.value);
    char* const arguments[]={const_cast<char*>(FL_ZENITY_EXECUTABLE),
        const_cast<char*>("--text-info"),const_cast<char*>("--title=Freelancer license"),
        const_cast<char*>("--width=800"),const_cast<char*>("--height=600"),
        const_cast<char*>("--checkbox=I have read and accept this license"),
        const_cast<char*>("--ok-label=Accept"),const_cast<char*>("--cancel-label=Decline"),
        const_cast<char*>(filename.c_str()),nullptr};
    // A license viewer needs no GPU context. Use GTK's real CPU renderer by
    // default, while respecting an explicitly configured desktop renderer.
    std::vector<std::string> environment;
    bool renderer=false;
    for (auto** value=environ;*value;++value) {
        environment.emplace_back(*value);
        if (environment.back().rfind("GSK_RENDERER=",0)==0) renderer=true;
    }
    if (!renderer) environment.emplace_back("GSK_RENDERER=cairo");
    std::vector<char*> childEnvironment;
    for (auto& value:environment) childEnvironment.push_back(value.data());
    childEnvironment.push_back(nullptr);
    const auto owner=getpid();
    const auto child=fork();
    if (child<0) { error="cannot start native license dialog";return LicenseDecision::Error; }
    if (child==0) {
        // Only async-signal-safe/syscall operations run after fork. Parent death
        // also terminates the dialog, including the fork/prctl race.
        if (prctl(PR_SET_PDEATHSIG,SIGTERM)!=0 || getppid()!=owner) _exit(126);
        execve(FL_ZENITY_EXECUTABLE,arguments,childEnvironment.data());
        _exit(127);
    }
    int status=0;
    pid_t waited;
    do { waited=waitpid(child,&status,0); } while (waited<0 && errno==EINTR);
    if (waited!=child || !WIFEXITED(status)) {
        error="native license dialog terminated abnormally";return LicenseDecision::Error;
    }
    if (WEXITSTATUS(status)==1) return LicenseDecision::Declined;
    if (WEXITSTATUS(status)!=0) {
        error="Zenity could not show the native license (exit "+std::to_string(WEXITSTATUS(status))+")";
        return LicenseDecision::Error;
    }
    if (!profile.write_key("license.ini","Freelancer","accepted-text",identity)) {
        error="cannot save explicit license consent in the XDG profile";return LicenseDecision::Error;
    }
    return LicenseDecision::Accepted;
}
}
