// Exercises the actual XML reader, RDL nodes/list/context and native path resolver.
#include "linux_port/platform.h"
#include "linux_port/path_util.h"
#include "common_text.h"
#include "common_text_internal.h"

#include <cstdio>
#include <cstring>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <new>
#include <unistd.h>

static int FailNewAfter = 0;
void* operator new(std::size_t size)
{
    if (FailNewAfter && !--FailNewAfter) throw std::bad_alloc();
    if (void* value = std::malloc(size ? size : 1)) return value;
    throw std::bad_alloc();
}
void operator delete(void* value) noexcept { std::free(value); }
void operator delete(void* value, std::size_t) noexcept { std::free(value); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    try { return operator new(size); }
    catch (...) { return nullptr; }
}
void operator delete(void* value, const std::nothrow_t&) noexcept { std::free(value); }

static int Failures = 0;
static int Checks = 0;
#define CHECK(cond, what)                                              \
    do { ++Checks; if (!(cond)) { ++Failures; std::printf("FAIL: %s\n", what); } } while (0)

static void WalkList(const RenderDisplayList& Rdl, int& tra, int& text, int& pos,
                     int& para, int& style, int& just, int& stack, std::wstring& texts)
{
    for (const FRdlListNode* C = Rdl.NodeList->Next; C != Rdl.NodeList; C = C->Next)
    {
        const RDLNode* N = C->Node;
        if (const TextNode* X = N->operator const TextNode*()) { ++text; texts += X->get_text(); }
        else if (const TRANode* X = N->operator const TRANode*()) ++tra;
        else if (const PositionNode* X = N->operator const PositionNode*()) ++pos;
        else if (const ParagraphNode* X = N->operator const ParagraphNode*()) ++para;
        else if (const StyleNode* X = N->operator const StyleNode*()) ++style;
        else if (const JustifyNode* X = N->operator const JustifyNode*()) ++just;
        else if (const AttribStackNode* X = N->operator const AttribStackNode*()) ++stack;
    }
}

static int SumKinds(int tra, int text, int pos, int para, int style, int just, int stack)
{
    return tra + text + pos + para + style + just + stack;
}

static XMLReader RdrX; // one production reader object for all read_buffer/read_file calls

int main()
{
    char temporary[] = "/tmp/fl-native-rdl-XXXXXX";
    if (!mkdtemp(temporary)) return 1;
    const std::filesystem::path fixture(temporary);
    // ---- A: full UTF-8 document through production read_buffer -----------------
    {
        RenderDisplayList rdl;
        std::wstring expectText;
        expectText += L"H";
        expectText += (wchar_t)0x00E9;   // é (raw UTF-8 C3 A9 in the doc)
        expectText += L"llo ";
        expectText += (wchar_t)0x00E4;  // raw C3 A4
        expectText += (wchar_t)0x00B4;  // raw C2 B4
        expectText += (wchar_t)0x00A7;  // raw C2 A7
        expectText += L" &";            // &amp; entity
        expectText += L" ";
        expectText += (wchar_t)0x00E9;  // &#233; entity
        const std::string docA =
            "<RDL>"
            "<TRA color=\"blue\" font=\"2\" mask=\"0xff\" def=\"0xffffff\" data=\"3\" id=\"0x1F\"/>"
            "<TEXT>H\xc3\xa9llo \xc3\xa4\xc2\xb4\xc2\xa7 &amp; &#233;</TEXT>"
            "<POS h=\"10\" v=\"-4.5\" relh=\"true\" relv=\"false\"/>"
            "<PARA/><STYLE id=\"7\"/><JUST loc=\"C\"/><PUSH/><POP/>"
            "</RDL>";
        bool ok = RdrX.read_buffer(rdl, docA.c_str(), (unsigned)docA.size());
        CHECK(ok, "A: valid UTF-8 doc parses true");
        int tra = 0, text = 0, pos = 0, para = 0, style = 0, just = 0, stack = 0;
        std::wstring texts;
        WalkList(rdl, tra, text, pos, para, style, just, stack, texts);
        CHECK(tra == 1 && text == 1 && pos == 1 && para == 1 && style == 1 && just == 1 && stack == 2,
              "A: node kinds TRA/TEXT/POS/PARA/STYLE/JUST/PUSH+POP");
        CHECK(rdl.Count == SumKinds(tra, text, pos, para, style, just, stack),
              "A: Count matches walked node cells");
        CHECK(texts == expectText, "A: TEXT run (raw UTF-8 + &amp; + &#233;) == expected wide text");
    }

    // ---- B: namespace-prefixed + default-namespace tags still dispatch ---------
    {
        RenderDisplayList rdl;
        const std::string docB =
            "<RDL>"
            "<a:TRA xmlns:a=\"urn:x\" mask=\"0xff\"/>"
            "<b:TEXT xmlns:b=\"urn:y\">ns-ok</b:TEXT>"
            "<TRA xmlns=\"urn:z\"/>"
            "</RDL>";
        bool ok = RdrX.read_buffer(rdl, docB.c_str(), (unsigned)docB.size());
        CHECK(ok, "B: namespaced TRA/TEXT parse true");
        int tra = 0, text = 0, pos = 0, para = 0, style = 0, just = 0, stack = 0;
        std::wstring texts;
        WalkList(rdl, tra, text, pos, para, style, just, stack, texts);
        CHECK(tra == 2 && text == 1, "B: local-name dispatch matched a:TRA, b:TEXT, default TRA");
        CHECK(texts == L"ns-ok", "B: namespaced TEXT text delivered");
    }

    // ---- C: UTF-16LE BOM + UTF-16BE buffers (Expat encoding detection) --------
    {
        const std::u16string u16 = u"<RDL><TEXT>\u00e9x \u6531</TEXT></RDL>";
        std::vector<char> buf;
        buf.push_back((char)0xFF);
        buf.push_back((char)0xFE); // UTF-16LE BOM
        for (char16_t c : u16)
        {
            buf.push_back((char)(unsigned char)(unsigned short)c);
            buf.push_back((char)(unsigned char)(((unsigned short)c >> 8) & 0xFF));
        }
        RenderDisplayList rdl;
        bool ok = RdrX.read_buffer(rdl, buf.data(), (unsigned)buf.size());
        CHECK(ok, "C-LE: UTF-16LE BOM buffer parses");
        int tra = 0, text = 0, pos = 0, para = 0, style = 0, just = 0, stack = 0;
        std::wstring texts;
        WalkList(rdl, tra, text, pos, para, style, just, stack, texts);
        CHECK(text == 1 && texts == (std::wstring() + (wchar_t)0x00E9 + L"x " + (wchar_t)0x6531),
              "C-LE: BOM consumed + UTF-16 text -> native wchar_t");
    }
    {
        const std::u16string u16 = u"<RDL><TEXT>\u00fcq</TEXT></RDL>";
        std::vector<char> buf;
        buf.push_back((char)0xFE);
        buf.push_back((char)0xFF); // UTF-16BE BOM
        for (char16_t c : u16)
        {
            buf.push_back((char)(unsigned char)(((unsigned short)c >> 8) & 0xFF));
            buf.push_back((char)(unsigned char)(unsigned short)c);
        }
        RenderDisplayList rdl;
        bool ok = RdrX.read_buffer(rdl, buf.data(), (unsigned)buf.size());
        CHECK(ok, "C-BE: UTF-16BE BOM buffer parses");
        int tra = 0, text = 0, pos = 0, para = 0, style = 0, just = 0, stack = 0;
        std::wstring texts;
        WalkList(rdl, tra, text, pos, para, style, just, stack, texts);
        CHECK(text == 1 && texts == (std::wstring() + (wchar_t)0x00FC + L"q"), "C-BE: BE text decoded");
    }

    // ---- D: malformed / truncated XML fails explicitly -------------------------
    {
        const char* bad[] = {
            "<RDL><TEXT>x",            // unclosed TEXT (truncated)
            "<RDL></TRA>",             // end-tag mismatch
            "<RDL",                    // truncated tag
            "<?xml <RDL/>",            // broken declaration
            "<RDL><TRA color=\"a",     // unterminated attribute
            "just text",               // no root element
        };
        for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
        {
            RenderDisplayList rdl;
            bool ok = RdrX.read_buffer(rdl, bad[i], (unsigned)std::strlen(bad[i]));
            CHECK(!ok, (std::string("D: malformed input #") + std::to_string(i)).c_str());
        }
    }

    // ---- E: invalid UTF-8 / over-range sequences in text fail explicitly -------
    {
        const std::string e1 = "<RDL><TEXT>\xC3\x28</TEXT></RDL>";   // bad continuation byte
        const std::string e2 = "<RDL><TEXT>\xF4\x90\x90\x90</TEXT></RDL>"; // > U+10FFFF
        RenderDisplayList r1, r2;
        CHECK(!RdrX.read_buffer(r1, e1.c_str(), (unsigned)e1.size()),
              "E: invalid UTF-8 continuation -> explicit false");
        CHECK(!RdrX.read_buffer(r2, e2.c_str(), (unsigned)e2.size()),
              "E: over-range codepoint -> explicit false");
    }

    // ---- F: read_file with case-flipped, backslash-laden path ------------------
    {
        std::error_code Ec;
        const std::filesystem::path root = fixture;
        if (!Ec)
        {
            const std::filesystem::path dir = root / "rdlx_t/RdlxCase";
            std::filesystem::create_directories(dir, Ec);
            const std::filesystem::path file = dir / "Doc.xml";
            std::ofstream f(file, std::ios::binary);
            f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<RDL><TEXT>file-ok</TEXT></RDL>";
            f.close();
            {
                RenderDisplayList rdl;
                const std::string request = fixture.string() + "/rdlx_t\\RDLXCASE\\doc.XML";
                bool ok = RdrX.read_file(rdl, request.c_str());
                CHECK(ok, "F: read_file resolves case-flipped/backslash path via fl_port");
                int tra = 0, text = 0, pos = 0, para = 0, style = 0, just = 0, stack = 0;
                std::wstring texts;
                WalkList(rdl, tra, text, pos, para, style, just, stack, texts);
                CHECK(text == 1 && texts == L"file-ok", "F: file content parsed via the same Expat path");
            }
            {
                RenderDisplayList rdl;
                const std::string missing = fixture.string() + "/rdlx_t/nope.xml";
                CHECK(!RdrX.read_file(rdl, missing.c_str()), "F: missing file -> explicit false");
            }
            {
                RenderDisplayList rdlN;
                CHECK(!RdrX.read_file(rdlN, nullptr), "F: null filename -> false");
            }
        }
    }

    // ---- G: parse the same buffer twice into the same list ---------------------
    {
        RenderDisplayList rdl;
        const std::string doc = "<RDL><TRA/><TEXT>twice</TEXT></RDL>";
        bool ok1 = RdrX.read_buffer(rdl, doc.c_str(), (unsigned)doc.size());
        bool ok2 = RdrX.read_buffer(rdl, doc.c_str(), (unsigned)doc.size());
        CHECK(ok1 && ok2, "G: repeated parses both true (no persistent state carried)");
        CHECK(rdl.Count == 4, "G: Count doubled across the two parses");
        int tra = 0, text = 0, pos = 0, para = 0, style = 0, just = 0, stack = 0;
        std::wstring texts;
        WalkList(rdl, tra, text, pos, para, style, just, stack, texts);
        CHECK(tra == 2 && text == 2 && texts == L"twicetwice", "G: both parses appended cleanly");
    }

    // ---- H: external entity reference is never fetched -------------------------
    {
        const auto external = fixture / "external.txt";
        { std::ofstream file(external); file << "EXTERNAL_ENTITY_MUST_NOT_BE_READ"; }
        const std::string doc =
            "<!DOCTYPE d [<!ENTITY e SYSTEM \"file://" + external.string() +
            "\">]><RDL><TEXT>&e;</TEXT></RDL>";
        RenderDisplayList rdl;
        // No XML_SetExternalEntityRefHandler is installed, so libexpat never fetches
        // the target (and performs no network I/O at all). Default libexpat leaves
        // such a reference unexpanded and the parse itself well-formed; the adapter
        // adds no fetch surface (MSXML's own behavior here is not claimed).
        RdrX.read_buffer(rdl, doc.c_str(), (unsigned)doc.size());
        int tra = 0, text = 0, pos = 0, para = 0, style = 0, just = 0, stack = 0;
        std::wstring texts;
        WalkList(rdl, tra, text, pos, para, style, just, stack, texts);
        CHECK(text == 1 && texts == L"", "H: external ref left unexpanded (nothing expanded)");
        CHECK(std::filesystem::exists(external), "H: external fixture left untouched");
    }

    {
        RenderDisplayList rdl;
        const char* astral = "<RDL><TEXT>\xf0\x9f\x9a\x80</TEXT></RDL>";
        CHECK(RdrX.read_buffer(rdl, astral, std::strlen(astral)), "supplementary UTF-8 parses");
        int tra=0, text=0, pos=0, para=0, style=0, just=0, stack=0;
        std::wstring content;
        WalkList(rdl, tra, text, pos, para, style, just, stack, content);
        CHECK(content == std::wstring(1, wchar_t(0x1f680)), "supplementary text uses one native wide character");
        CHECK(!RdrX.read_buffer(rdl, nullptr, 1) && !RdrX.read_buffer(rdl, "", 0),
              "null and empty input are rejected");
    }
    for (int failAt : {1, 2}) {
        RenderDisplayList rdl;
        const char* doc = "<RDL><TRA/></RDL>";
        FailNewAfter = failAt;
        const bool parsed = RdrX.read_buffer(rdl, doc, std::strlen(doc));
        FailNewAfter = 0;
        CHECK(!parsed && rdl.Count == 0 && rdl.NodeList->Next == rdl.NodeList &&
              rdl.NodeList->Prev == rdl.NodeList, "callback allocation failure preserves a destructible RDL list");
    }
    std::filesystem::remove_all(fixture);
    std::printf("checks=%d failures=%d\n", Checks, Failures);
    return Failures == 0 ? 0 : 1;
}
