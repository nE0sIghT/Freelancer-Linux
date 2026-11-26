#include "common_reputation.h"
#include "server_savefile.h"
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

int main()
{
    char path[] = "/tmp/freelancer-reputation-XXXXXX";
    const int fd = mkstemp(path);
    if (fd < 0) return 1;
    close(fd);
    TString<16> first{};
    TString<16> second{};
    TString<16> third{};
    TString<16> fourth{};
    first = "alpha_grp";
    second = "beta_grp";
    third = "gamma_grp";
    fourth = "delta_grp";
    Reputation::Shutdown();
    Reputation::set(first, nullptr, 0);
    Reputation::set(second, nullptr, 0);
    Reputation::set(third, nullptr, 0);
    Reputation::set(fourth, nullptr, 0);
    const unsigned a = Reputation::get_id(first);
    const unsigned b = Reputation::get_id(second);
    const unsigned c = Reputation::get_id(third);
    const unsigned d = Reputation::get_id(fourth);
    if (a == 0xffffffffu || b == 0xffffffffu || c == 0xffffffffu ||
        d == 0xffffffffu || a == b || a == c || a == d ||
        b == c || b == d || c == d) return 2;
    if (Reputation::affect_relation(a, b, 0.5f) != 0 ||
        Reputation::affect_relation(b, a, -0.5f) != 0 ||
        Reputation::affect_relation(a, c, 0.25f) != 0 ||
        Reputation::affect_relation(a, d, -0.25f) != 0) return 3;
    {
        SaveGame_Writer writer;
        if (!writer.Open(path)) return 4;
        Reputation::Relation updates[] = {{b, 0.75f}, {c, -0.75f}, {d, 0.25f}};
        for (int i = 0; i < 4; ++i) {
            // The client replaces a group's relation set when receiving updates.
            Reputation::set(first, updates, 3);
            float feeling = 0;
            if (Reputation::get_feelings_towards(a, b, feeling) != 0 ||
                feeling != 0.75f) return 7;
            Reputation::Save(&writer);
        }
        if (writer.HadWriteError()) return 5;
        writer.Close();
    }
    Reputation::Shutdown();
    if (unlink(path)) return 6;
    return 0;
}
