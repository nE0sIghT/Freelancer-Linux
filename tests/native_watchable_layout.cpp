// amd64-watchable-layout-6c231f7 (baseline 5912463) focused functional check.
// Exercises the real Common.dll exports of the Watchable/BaseWatcher intrusive
// chain, CommReferrable, MarshalBuffer (wire-format goldens + the LP64
// get_U32 slot fix) and the StateMachineMessage clone path.
// Synthetic data only; links against production Common.
//
// Layout evidence here is runtime sizeof/offsetof, which holds identically
// compiled for i686 and LP64 (the file compiles on i686 today; every check
// uses width-independent expressions).

#include "common_net.h"
#include "common_goods.h"

#include <cwchar>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int Failures = 0;

void Check(bool Cond, const char* What)
{
    if (!Cond)
    {
        std::printf("FAIL: %s\n", What);
        ++Failures;
    }
}

#define CHECK(cond) Check((cond), #cond)

// Fixed-width helpers keep every comparison meaningful on both widths.
using u64 = unsigned long long;

struct WatchedThing
{
    Watchable Head;
};

} // namespace

int main()
{
    std::printf("ptr=%d sizeof(Watchable)=%d sizeof(BaseWatcher)=%d sizeof(CommReferrable)=%d\n",
                (int)sizeof(void*), (int)sizeof(Watchable), (int)sizeof(BaseWatcher),
                (int)sizeof(CommReferrable));

    // ---- layout invariants (width-independent expressions) ----
    CHECK(sizeof(Watchable) == sizeof(void*));
    CHECK(sizeof(BaseWatcher) == 2 * sizeof(void*));
    CHECK(offsetof(CommReferrable, MsgIdPrefix) == sizeof(void*));
#if __SIZEOF_POINTER__ == 4
    CHECK(sizeof(CommReferrable) == 0x48);
#else
    CHECK(sizeof(CommReferrable) == 0x50); // vptr + TString<64> + tail pad
#endif
    CHECK(offsetof(SMEventData, EventType) == sizeof(void*));
    CHECK(offsetof(StateMachineMessage, MessageType) == sizeof(void*));
    CHECK(sizeof(MarshalBuffer) >= 3 * sizeof(void*) + 3 * sizeof(int));

    // ---- Watchable / BaseWatcher intrusive chain ----
    WatchedThing Thing;
    BaseWatcher W1, W2, W3;
    W1.set(&Thing.Head);
    W2.set(&Thing.Head);
    W3.set(&Thing.Head);
    CHECK(W1.target() == &Thing.Head);
    CHECK(W2.target() == &Thing.Head);
    CHECK(W3.target() == &Thing.Head);
    const unsigned int Count = Thing.Head.unwatch();
    CHECK(Count == 3u);
    CHECK(W1.target() == nullptr);
    CHECK(W3.target() == nullptr);

    // Re-watch after unwatch, then destroy the MIDDLE node: retail detaches it
    // from the chain (~BaseWatcher), so the remaining two still unwatch clean.
    W1.set(&Thing.Head);
    { BaseWatcher Middle; Middle.set(&Thing.Head); W3.set(&Thing.Head); }
    CHECK(Thing.Head.unwatch() == 2u);
    CHECK(W1.target() == nullptr && W3.target() == nullptr);

    // The second retail ctor overload guards the literal 0x8 sentinel.
    Watchable* Sent = reinterpret_cast<Watchable*>(static_cast<std::uintptr_t>(8));
    BaseWatcher  Guarded(&Sent);
    CHECK(Guarded.target() == nullptr);
    Watchable* Real = &Thing.Head;
    BaseWatcher FromSlot(&Real);
    CHECK(FromSlot.target() == &Thing.Head);
    FromSlot.set(nullptr); // dtor of Thing.Head at scope end sees an empty chain

    // ---- CommReferrable ----
    CommReferrable Ref;
    CHECK(Ref.HasVoiceInfo() == false);
    Ref.MsgIdPrefix = "PREFIX";
    CHECK(Ref.HasVoiceInfo() == true);
    CHECK(Ref.GetMsgIdPrefix().Length == 6u);
    CHECK(Ref.GetMsgIdPrefix() == "PREFIX");

    // ---- MarshalBuffer: wire-format golden (must be byte-identical on i686
    // and LP64; the put side is fixed-width) ----
    unsigned char Wire[64];
    MarshalBuffer Wr;
    Wr.use_write_buffer(Wire, sizeof(Wire));
    Wr.put_U8(0xAB);
    Wr.put_U16(0x1234);
    Wr.put_U32(0xDEADBEEFUL);
    Wr.put_int(-3);
    Wr.put_float(0.5f);
    Wr.put_bool(true);
    Wr.put_string("hi");
    Wr.put_FL_ID(0x11223344u);
    Wr.put_string(nullptr);
    const int Written = Wr.get_num_written();
    CHECK(Written == 30); // 1+2+4+4+4+1+(4+2)+4+4
    const unsigned char Golden[] = {
        0xAB,             // U8
        0x34, 0x12,       // U16 LE
        0xEF, 0xBE, 0xAD, 0xDE, // U32 LE
        0xFD, 0xFF, 0xFF, 0xFF, // int -3
        0x00, 0x00, 0x00, 0x3F, // float 0.5
        0x01,             // bool true (one byte)
        0x02, 0x00, 0x00, 0x00, 'h', 'i', // string len + bytes
        0x44, 0x33, 0x22, 0x11,           // FL_ID LE
        0xFF, 0xFF, 0xFF, 0xFF            // null string sentinel -1
    };
    CHECK(memcmp(Wire, Golden, sizeof(Golden)) == 0);
    CHECK(Wr.is_empty() == false);

    // Read the same fixed-width representation.
    MarshalBuffer Rd;
    Rd.use_read_buffer(Golden, sizeof(Golden));
    CHECK(Rd.get_U8() == 0xAB);
    CHECK(Rd.get_U16() == 0x1234);
    const unsigned long U32 = Rd.get_U32();
    CHECK((u64)U32 == 0xDEADBEEFull);            // no leaked high half
    CHECK((u64)(U32 >> 16 >> 16) == 0ull);       // explicit 64-bit view
    CHECK(Rd.get_int() == -3);
    CHECK(Rd.get_float() == 0.5f);
    CHECK(Rd.get_bool() == true);
    char* Str = Rd.get_string();
    CHECK(Str != nullptr && strcmp(Str, "hi") == 0);
    free(Str);
    CHECK(Rd.get_FL_ID() == 0x11223344u);
    CHECK(Rd.get_string() == nullptr);           // sentinel
    // Wide strings use UTF-16 code units even on hosts with 32-bit wchar_t.
    constexpr wchar_t Wide[] = L"\u0416\U0001F680";
    const unsigned char WideGolden[] = {
        3, 0, 0, 0, 0x16, 0x04, 0x3d, 0xd8, 0x80, 0xde,
        0x78, 0x56, 0x34, 0x12, 0xff, 0xff, 0xff, 0xff
    };
    Wr.use_write_buffer(Wire, sizeof(Wire));
    Wr.put_wstring(Wide);
    Wr.put_image(0x12345678UL);
    Wr.put_wstring(nullptr);
    CHECK(Wr.get_num_written() == sizeof(WideGolden));
    CHECK(memcmp(Wire, WideGolden, sizeof(WideGolden)) == 0);
    Rd.use_read_buffer(WideGolden, sizeof(WideGolden));
    wchar_t* Text = Rd.get_wstring();
    CHECK(Text != nullptr && std::wcscmp(Text, Wide) == 0);
    free(Text);
    unsigned long Image = ~0UL;
    Rd.get_image(&Image);
    CHECK(Image == 0x12345678UL);
    CHECK(Rd.get_wstring() == nullptr);

    // get_string_to_buffer truncation keeps the cursor aligned (the port fix):
    unsigned char Two[10] = {0x05, 0x00, 0x00, 0x00, 'A', 'B', 'C', 'D', 0x7E, 0x7F};
    MarshalBuffer Tb;
    Tb.use_read_buffer(Two, sizeof(Two));
    char Buf[4];
    Tb.get_string_to_buffer(Buf, 4);
    CHECK(strcmp(Buf, "ABC") == 0);
    CHECK(Tb.get_U8() == 0x7F); // cursor skipped the FULL length (4 hdr + 3 + 2, 'D' and 0x7E consumed by the skip)

    // ---- StateMachineMessage clone through the typed operator new path ----
    StateMachineMessage* Msg = new StateMachineMessage(1.5f, 7u, 8u, 9u, -1);
    CHECK(Msg->get_message_type() == 7u);
    StateMachineMessage* Clone = Msg->clone();
    CHECK(Clone != nullptr && Clone != Msg);
    CHECK(Clone->get_message_type() == 7u);
    CHECK(Clone->get_delivery_time() == 1.5f);
    delete Clone;
    delete Msg;

    // ---- MPCritSec raw-copy operator= (width-independent memmove) ----
    MPCritSec A, B;
    B = A;
    CHECK(memcmp(&A, &B, sizeof(MPCritSec)) == 0);

    std::printf("%s (failures=%d)\n", Failures == 0 ? "PASS" : "FAIL", Failures);
    return Failures == 0 ? 0 : 1;
}
