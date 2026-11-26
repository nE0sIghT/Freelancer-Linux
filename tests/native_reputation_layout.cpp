// Exercise VibeValue layout, copy behavior, and the native reputation store.

#include "common_reputation.h"
#include "common_text.h"

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <vector>

static int Failures = 0;
static int Checks = 0;
#define CHECK(expr) do { ++Checks; if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++Failures; } } while (0)

namespace
{
    typedef Reputation::Vibe::VibeValue VibeValue;
    typedef Reputation::Vibe::AttitudeDelta AttitudeDelta;

    void ProbeLayout()
    {
        const bool b32 = sizeof(void*) == 4;
        std::printf("sizeof(void*)=%zu sizeof(unsigned long)=%zu sizeof(wchar_t)=%zu\n",
                    sizeof(void*), sizeof(unsigned long), sizeof(wchar_t));
        // Sizes (measured; the runtime twin of the compile-time pins).
        CHECK(sizeof(VibeValue) == (b32 ? 0xBC : 0xE8));
        CHECK(sizeof(FmtStr) == (b32 ? 0x18 : 0x20));
        CHECK(sizeof(Reputation::Vibe::GroupFeeling) == 0x08);
        CHECK(sizeof(Reputation::Relation) == 0x08);
        // Offsets fixed by the family's dual-width asserts.
        CHECK(offsetof(VibeValue, Affiliation) == 0x00);
        CHECK(offsetof(VibeValue, AttitudeTowardsPlayer) == 0x04);
        CHECK(offsetof(VibeValue, ClientID) == 0x08);
        CHECK(offsetof(VibeValue, AffiliationGroup) == (b32 ? 0x0C : 0x10));
        CHECK(offsetof(VibeValue, Name1) == (b32 ? 0x10 : 0x18));
        CHECK(offsetof(VibeValue, Name2) == (b32 ? 0x28 : 0x38));
        CHECK(offsetof(VibeValue, Infocard) == (b32 ? 0x40 : 0x58));
        CHECK(offsetof(VibeValue, DisplayName) == (b32 ? 0x44 : 0x5C));
        CHECK(offsetof(VibeValue, Rank) == offsetof(VibeValue, DisplayName) + 0x18 * sizeof(wchar_t));
        CHECK(offsetof(VibeValue, Deltas) == offsetof(VibeValue, Rank) + (b32 ? 0x08 : 0x0C));
    }

    void FillDelta(AttitudeDelta* N, unsigned GroupId, float Delta, AttitudeDelta* Next)
    {
        N->GroupId = GroupId;
        N->Delta = Delta;
        N->Next = Next;
    }

    void ProbeVibeValueSemantics()
    {
        // 1. Production default-ctor invariants (common_vibe.cpp:370).
        VibeValue A;
        CHECK(A.Affiliation == 0xffffffffu);
        CHECK(A.AttitudeTowardsPlayer == 0.0f);
        CHECK(A.ClientID == 0u);
        CHECK(A.AffiliationGroup == nullptr);
        CHECK(A.Infocard == 0u);
        CHECK(A.Rank == 0u);
        CHECK(A.Deltas == nullptr);
        CHECK(A.DisplayName[0] == L'\0');

        // 2. Populate A through the members the accessors use, incl. real FmtStr
        //    payload and a two-node delta list (the dtor owns the list).
        A.Name1.begin_mad_lib(0xDEADBEEFu);
        A.Name1.append_string(0x0A0B0C0Du);
        A.Name1.append_int(0x44556677u);
        wchar_t Name[] = { L'V', L'I', L'B', L'E', L'-', L'G', L'R', L'O', L'U', L'P',
                           L'0', L'1', L'2', L'3', L'4', L'5', L'6', L'7', L'8', L'9', L'A', L'B', L'C' };
        for (unsigned i = 0; i < 23; ++i) A.DisplayName[i] = Name[i];
        A.DisplayName[23] = L'\0';
        A.Rank = 7;
        A.Infocard = 0x1234;
        A.ClientID = 0x55;
        A.AttitudeTowardsPlayer = 1.5f;
        A.GroupFeelings.push_back(Reputation::Vibe::GroupFeeling{ 0xAAu, -0.25f });
        AttitudeDelta* N2 = new AttitudeDelta();
        AttitudeDelta* N1 = new AttitudeDelta();
        FillDelta(N2, 2, -1.5f, nullptr);
        FillDelta(N1, 1, 0.5f, N2);
        A.Deltas = N1;

        // 3. Copy ctor (ctor defaults + CopyFieldsFrom): fields + independent nodes.
        VibeValue B(A);
        CHECK(B.Affiliation == 0xffffffffu);
        CHECK(B.ClientID == 0x55);
        CHECK(B.Rank == 7);
        CHECK(B.Infocard == 0x1234);
        CHECK(B.AttitudeTowardsPlayer == 1.5f);
        CHECK(wcsncmp(B.DisplayName, A.DisplayName, 23) == 0);
        CHECK(B.Deltas != nullptr && B.Deltas != A.Deltas);
        // CopyFieldsFrom PREPENDS while traversing, so the copy is reversed vs A.
        CHECK(B.Deltas->GroupId == 2 && B.Deltas->Next && B.Deltas->Next->GroupId == 1);
        CHECK(B.Deltas->Next->Next == nullptr);
        CHECK(B.GroupFeelings.size() == 1 && B.GroupFeelings[0].GroupId == 0xAAu);
        {
            char BufA[128], BufB[128];
            const int WA = A.Name1.flatten(BufA, sizeof(BufA));
            const int WB = B.Name1.flatten(BufB, sizeof(BufB));
            CHECK(WA > 0 && WA == WB && std::memcmp(BufA, BufB, WA) == 0);
        }

        // 4. operator= frees this->list first, then copies: exactly the source's list.
        VibeValue C;
        AttitudeDelta* N3 = new AttitudeDelta();
        FillDelta(N3, 99, 0.0f, nullptr);
        C.Deltas = N3;
        C = B;
        int Count = 0;
        for (AttitudeDelta* N = C.Deltas; N != nullptr; N = N->Next) ++Count;
        CHECK(Count == 2);
        CHECK(C.Rank == 7 && C.Infocard == 0x1234 && C.ClientID == 0x55);

        // 5. CopyFieldsFrom PREPENDS (documented retail asymmetry): C keeps its 2
        //    nodes and gains A's 2 in front (traversal order 2,1 then 1,2).
        C.CopyFieldsFrom(A);
        std::vector<unsigned> Order;
        for (AttitudeDelta* N = C.Deltas; N != nullptr; N = N->Next) Order.push_back(N->GroupId);
        CHECK(Order.size() == 4);
        if (Order.size() == 4)
            CHECK(Order[0] == 2 && Order[1] == 1 && Order[2] == 1 && Order[3] == 2);

        // 6. DisplayName truncation at 0x17 (CopyFieldsFrom wcsncpy bound + NUL).
        //    The buffer itself is wchar_t[0x18]; stay inside it on the source too.
        VibeValue Src;
        for (int i = 0; i < 0x18; ++i) Src.DisplayName[i] = L'x';
        VibeValue D;
        D.CopyFieldsFrom(Src);
        CHECK(D.DisplayName[0x16] == L'x');
        CHECK(D.DisplayName[0x17] == L'\0');

        // 7. Self-assignment guard keeps the list (no premature free).
        const unsigned Ids[] = { C.Deltas->GroupId, C.Deltas->Next->GroupId };
        C = C;
        CHECK(C.Deltas->GroupId == Ids[0]);
        CHECK(C.Deltas->Next->GroupId == Ids[1]);
    }

    void ProbeVibeStore()
    {
        // A synthetic group so SetAffiliation's registry lookup can succeed.
        TString<16> GroupName;
        GroupName = "repl_grp";
        Reputation::set(GroupName, nullptr, 0);
        const unsigned GroupId = Reputation::get_id(GroupName);
        CHECK(GroupId != 0xffffffffu);

        Reputation::Vibe::FreeDynamic();
        const unsigned Before = Reputation::Vibe::Count();

        const int Key = 1234;
        CHECK(Reputation::Vibe::EnsureExists(Key) == 0);
        CHECK(Reputation::Vibe::Count() == Before + 1);
        CHECK(Reputation::Vibe::Verify(Key));

        unsigned Aff = 0;
        CHECK(Reputation::Vibe::GetAffiliation(Key, Aff, false) == 0);
        CHECK(Aff == 0xffffffffu); // default record

        CHECK(Reputation::Vibe::SetAffiliation(Key, GroupId, false) == 0);
        Aff = 0;
        CHECK(Reputation::Vibe::GetAffiliation(Key, Aff, false) == 0);
        CHECK(Aff == GroupId);

        CHECK(Reputation::Vibe::SetClientID(Key, 0x77) == 0);
        CHECK(Reputation::Vibe::GetClientID(Key) == 0x77u);

        CHECK(Reputation::Vibe::Free(Key) == 0);
        CHECK(Reputation::Vibe::Count() == Before);
    }
}

int main()
{
    ProbeLayout();
    ProbeVibeValueSemantics();
    ProbeVibeStore();
    std::printf("checks=%d failures=%d\n", Checks, Failures);
    return Failures ? 1 : 0;
}
