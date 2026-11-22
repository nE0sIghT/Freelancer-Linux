// Golden retail records exercise the actual Common binary reader and writer.
#include "common_text.h"
#include "common_text_internal.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int Failures;
static int Checks;
#define CHECK(expr) do { ++Checks; if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++Failures; } } while (0)

static std::wstring Text(const RenderDisplayList& list)
{
    std::wstring result;
    for (auto* cell = list.NodeList->Next; cell != list.NodeList; cell = cell->Next)
        if (auto* text = cell->Node->operator const TextNode*()) result += text->get_text();
    return result;
}

int main()
{
    // A TRA, unaligned POS/TEXT/PARA/STYLE records; text includes a surrogate pair
    // and an isolated surrogate. These bytes are independent of the encoder.
    const unsigned char bytes[] = {
        1,0,0,0, 8,0,0,0, 0x44,0x33,0x22,0x11, 0xff,0xff,0xff,0xff,
        4,0,0,0, 9,0,0,0, 3, 0,0,0x90,0xc0, 0,0,0x20,0x41,
        2,0,0,0, 12,0,0,0, 0x41,0, 0xe9,0, 0x3d,0xd8,0x80,0xde, 0,0xd8, 0,0,
        5,0,0,0, 0,0,0,0,
        6,0,0,0, 2,0,0,0, 7,0
    };
    const std::string golden(reinterpret_cast<const char*>(bytes), sizeof(bytes));
    const std::wstring expected = {L'A', wchar_t(0xe9), wchar_t(0x1f680), wchar_t(0xd800)};
    BinaryRDLReader reader;
    BinaryRDLWriter writer;
    RenderDisplayList source;
    TextRenderAttributes attrs;
    attrs.Packed = 0x11223344;
    TRANode tra;
    tra.set_attributes(attrs, 0xffffffff);
    PositionNode pos;
    pos.set_rel_h(true);
    pos.set_rel_v(true);
    pos.set_pos(10.f, -4.5f);
    TextNode text;
    text.set_text(expected.c_str(), expected.size());
    ParagraphNode para;
    StyleNode style(7);
    for (RDLNode* node : std::array<RDLNode*, 5>{&tra, &pos, &text, &para, &style})
        InsertRdlCloneBefore(source, source.NodeList, node);

    std::vector<char> output(golden.size() + 2, '\x5a');
    unsigned int written = 999;
    CHECK(writer.write_buffer(source, output.data() + 1, golden.size(), written));
    CHECK(written == golden.size());
    CHECK(std::memcmp(output.data() + 1, golden.data(), golden.size()) == 0);
    CHECK(output.front() == '\x5a' && output.back() == '\x5a');

    const std::string unaligned = "!" + golden;
    RenderDisplayList decoded;
    CHECK(reader.read_buffer(decoded, unaligned.data() + 1, golden.size()));
    CHECK(Text(decoded) == expected);
    CHECK(decoded.Count == 4); // Retail skips PARA because its Length is zero.
    auto* decodedPos = decoded.NodeList->Next->Next->Node->operator PositionNode*();
    CHECK(decodedPos && decodedPos->is_rel_h() && decodedPos->is_rel_v());
    CHECK(decodedPos && decodedPos->get_pos_h() == 10.f && decodedPos->get_pos_v() == -4.5f);

    wchar_t extracted[8] = {};
    unsigned int untouched = 0x12345678;
    CHECK(!reader.extract_text_from_buffer(extracted, 8, untouched, golden.data(), golden.size()));
    CHECK(std::wstring(extracted) == expected); // Retail STYLE sets failure, retaining text.
    CHECK(untouched == 0x12345678);
    std::array<wchar_t, 4> shortText = {L'!',L'!',L'!',L'!'};
    CHECK(reader.extract_text_from_buffer(shortText.data() + 1, 2, untouched,
                                          golden.data() + 33, 20));
    CHECK(shortText[0] == L'!' && shortText[1] == L'A' && shortText[2] == 0 && shortText[3] == L'!');
    CHECK(!reader.extract_text_from_buffer(shortText.data(), 0, untouched, nullptr, 0));
    CHECK(shortText[0] == L'!');
    CHECK(!reader.extract_text_from_buffer(nullptr, 1, untouched, nullptr, 0));
    CHECK(reader.extract_text_from_buffer(extracted, 8, untouched, nullptr, 0));
    CHECK(extracted[0] == 0);
    CHECK(reader.read_buffer(decoded, nullptr, 0));
    CHECK(!reader.read_buffer(decoded, nullptr, 1));

    const std::array<unsigned int, 6> boundaries = {0, 16, 33, 53, 61, 71};
    for (unsigned int size = 0; size < golden.size(); ++size)
    {
        bool boundary = false;
        for (auto value : boundaries) if (value == size) boundary = true;
        RenderDisplayList partial;
        CHECK(reader.read_buffer(partial, golden.data(), size) == boundary);
        std::vector<char> small(size + 2, '\x5a');
        written = 999;
        CHECK(!writer.write_buffer(source, small.data() + 1, size, written));
        unsigned int complete = 0;
        for (auto value : boundaries) if (value <= size) complete = value;
        CHECK(written == complete);
        CHECK(std::memcmp(small.data() + 1, golden.data(), written) == 0);
        CHECK(small.front() == '\x5a' && small.back() == '\x5a');
    }

    // Bounded malformed records: oversized/odd/unterminated strings and short PODs.
    const std::vector<std::string> bad = {
        std::string("\2\0\0\0\xff\xff\xff\xff", 8),
        std::string("\2\0\0\0\1\0\0\0\0", 9),
        std::string("\2\0\0\0\2\0\0\0A\0", 10),
        std::string("\1\0\0\0\1\0\0\0\0", 9),
        std::string("\4\0\0\0\1\0\0\0\0", 9),
        std::string("\6\0\0\0\1\0\0\0\0", 9)
    };
    for (const auto& record : bad)
    {
        RenderDisplayList invalid;
        CHECK(!reader.read_buffer(invalid, record.data(), record.size()));
    }
    for (const auto& record : {bad[0], bad[1], bad[2]})
        CHECK(!reader.extract_text_from_buffer(extracted, 8, untouched, record.data(), record.size()));

    RenderDisplayList borrowed;
    const wchar_t borrowedText[] = {L'A', wchar_t(0x1f680), L'Z'};
    TextPtrNode ptr(borrowedText, 2); // Deliberately no terminator in the referenced extent.
    InsertRdlCloneBefore(borrowed, borrowed.NodeList, &ptr);
    const unsigned char ptrBytes[] = {2,0,0,0,8,0,0,0,0x41,0,0x3d,0xd8,0x80,0xde,0,0};
    char ptrOutput[16];
    CHECK(writer.write_buffer(borrowed, ptrOutput, sizeof(ptrOutput), written));
    CHECK(written == sizeof(ptrBytes) && std::memcmp(ptrOutput, ptrBytes, written) == 0);
    RenderDisplayList nested;
    RDLRefNode ref(borrowed);
    InsertRdlCloneBefore(nested, nested.NodeList, &ref);
    CHECK(writer.write_buffer(nested, ptrOutput, sizeof(ptrOutput), written));
    CHECK(written == sizeof(ptrBytes) && std::memcmp(ptrOutput, ptrBytes, written) == 0);
    CHECK(!writer.write_buffer(source, nullptr, 999, written) && written == 0);
    RenderDisplayList empty;
    CHECK(writer.write_buffer(empty, nullptr, 0, written) && written == 0);
    std::printf("checks=%d failures=%d\n", Checks, Failures);
    return Failures ? 1 : 0;
}
