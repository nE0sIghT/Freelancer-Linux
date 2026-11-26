// Exercise native RichText layouts, list and stack behavior, and binary RDL bytes.

#include "common_text.h"
#include "common_text_internal.h"

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

static int Failures = 0;
static int Checks = 0;
#define CHECK(expr) do { ++Checks; if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++Failures; } } while (0)

namespace
{
    // Concrete device so the abstract base can be instantiated. Every pure slot only
    // counts calls; the layout/stack behavior under test is all production code.
    class MockDevice : public TextRenderContext
    {
    public:
        mutable int Calls = 0; // the pure slots under test are const
        mutable RECT LastClip = {}; // written from const get_clip_rect/set_clip_rect paths

        virtual ~MockDevice() {}

        virtual int get_cell_width() const override { ++Calls; return 8; }
        virtual int get_cell_height() const override { ++Calls; return 16; }
        virtual void get_text_visual_size(const wchar_t*, VisualSize& Size, int) const override
        { ++Calls; Size = VisualSize{ 80, 16, 12, 4 }; }
        virtual void get_font_metrics(int& Ascent, int& Descent) const override
        { ++Calls; Ascent = 12; Descent = 4; }
        virtual void get_text_fit(const wchar_t*, int, int& FitCount, int*, VisualSize& Size, int) const override
        { ++Calls; FitCount = 0; Size = VisualSize{ 80, 16, 12, 4 }; }
        virtual void execute_text(const wchar_t*, bool, int) override { ++Calls; }
        virtual void execute_image(const Image*, bool) override { ++Calls; }
        virtual void set_clip_rect(const RECT& ClipRect) override { ++Calls; LastClip = ClipRect; }
        virtual void get_clip_rect(RECT& OutRect) override { ++Calls; OutRect = LastClip; }
        virtual Image* create_image(const char* const) override { ++Calls; return nullptr; }
        virtual void destroy_image(Image* Img) override { ++Calls; (void)Img; }
    };

    void ProbeLayout()
    {
        const bool b32 = sizeof(void*) == 4;
        std::printf("sizeof(void*)=%zu sizeof(unsigned long)=%zu\n", sizeof(void*), sizeof(unsigned long));

        // Sizes: identical expressions must hold on each width (the header pins these
        // at compile time; asserting them here makes the run observable).
        CHECK(sizeof(TextRenderAttributes) == (b32 ? 0x04 : 0x08));
        CHECK(sizeof(TextRenderContext::State) == (b32 ? 0x20 : 0x28));
        CHECK(sizeof(TextRenderContext::FontDesc) == (b32 ? 0x0C : 0x18));
        CHECK(sizeof(TextRenderContext) == (b32 ? 0x3C : 0x68));
        CHECK(sizeof(DeviceTRC) == (b32 ? 0x50 : 0x80));
        CHECK(sizeof(RDLNode) == (b32 ? 0x04 : 0x08));
        CHECK(sizeof(NullNode) == (b32 ? 0x04 : 0x08));
        CHECK(sizeof(TRANode) == (b32 ? 0x14 : 0x20));
        CHECK(sizeof(TextPtrNode) == (b32 ? 0x0C : 0x18));
        CHECK(sizeof(AttribStackNode) == (b32 ? 0x08 : 0x10));
        CHECK(sizeof(ImageNode) == (b32 ? 0x08 : 0x10));
        CHECK(sizeof(PositionNode) == (b32 ? 0x10 : 0x18));
        CHECK(sizeof(ParagraphNode) == (b32 ? 0x04 : 0x08));
        CHECK(sizeof(JustifyNode) == (b32 ? 0x08 : 0x10));
        CHECK(sizeof(ClipNode) == (b32 ? 0x14 : 0x18));
        CHECK(sizeof(StyleNode) == (b32 ? 0x08 : 0x10));
        CHECK(sizeof(RDLRefNode) == (b32 ? 0x08 : 0x10));
        CHECK(sizeof(FRdlListNode) == (b32 ? 0x0C : 0x18));
        CHECK(sizeof(RenderDisplayList) == (b32 ? 0x0C : 0x18));
        CHECK(sizeof(BinaryRDLReader) == (b32 ? 0x04 : 0x08));
        CHECK(sizeof(BinaryRDLWriter) == (b32 ? 0x04 : 0x08));
        CHECK(sizeof(XMLReader) == (b32 ? 0x04 : 0x08));
        CHECK(sizeof(XMLWriter) == (b32 ? 0x04 : 0x08));
        // The GDI shim keeps the Win32 font structures fixed-width.
        CHECK(sizeof(LOGFONTA) == 0x3C);
        CHECK(sizeof(TEXTMETRICA) == 0x38);

        // Offsets of the public list-walk members.
        CHECK(offsetof(FRdlListNode, Next) == 0x00);
        CHECK(offsetof(FRdlListNode, Prev) == (b32 ? 0x04 : 0x08));
        CHECK(offsetof(FRdlListNode, Node) == (b32 ? 0x08 : 0x10));
        CHECK(offsetof(RenderDisplayList, NodeList) == (b32 ? 0x04 : 0x08));
        CHECK(offsetof(RenderDisplayList, Count) == (b32 ? 0x08 : 0x10));
    }

    void ProbeRdlList()
    {
        // FRdlListNode cells: production insertion, count and iteration on both widths.
        RenderDisplayList Rdl;
        CHECK(Rdl.NodeList != nullptr);           // ctor allocates the sentinel
        CHECK(Rdl.Count == 0);

        TextRenderAttributes Attrs; Attrs.Packed = 0x11223344;
        TRANode Tra; Tra.set_attributes(Attrs, 0xFFFFFFFFu);
        StyleNode Style(7);
        ParagraphNode Para;
        InsertRdlCloneBefore(Rdl, Rdl.NodeList, &Tra);
        InsertRdlCloneBefore(Rdl, Rdl.NodeList, &Style);
        InsertRdlCloneBefore(Rdl, Rdl.NodeList, &Para);
        CHECK(Rdl.Count == 3);

        int Cells = 0;
        for (const FRdlListNode* C = Rdl.NodeList->Next; C != Rdl.NodeList; C = C->Next)
            ++Cells;
        CHECK(Cells == 3);
        CHECK(Rdl.NodeList->Prev->Node->operator const ParagraphNode*() != nullptr);

        // Deep copy: the copy gets its own cells; mutating it must not touch the original.
        {
            RenderDisplayList Copy(Rdl);
            CHECK(Copy.Count == 3);
            CHECK(Copy.NodeList != Rdl.NodeList);
            TextNode Extra(L"x", 1);
            InsertRdlCloneBefore(Copy, Copy.NodeList, &Extra);
            CHECK(Copy.Count == 4);
            CHECK(Rdl.Count == 3);
        }
        CHECK(Rdl.Count == 3);
    }

    void ProbeTrcStacks()
    {
        MockDevice Ctx;

        // vtable dispatch works at host width.
        CHECK(Ctx.get_cell_width() == 8);
        CHECK(Ctx.Calls == 1);

        // position/origin accessors (retail +0x2C..+0x38).
        Ctx.set_pos(10, 20);
        Ctx.set_origin(-5, -7);
        CHECK(Ctx.get_pos_h() == 10 && Ctx.get_pos_v() == 20);
        CHECK(Ctx.get_origin_h() == -5 && Ctx.get_origin_v() == -7);

        // State stack round-trip through the production push_state/pop_state.
        CHECK(Ctx.StateStack.empty());
        Ctx.push_state();
        CHECK(Ctx.StateStack.size() == 1);
        CHECK(Ctx.StateStack.front().PosV == 20 && Ctx.StateStack.front().PosH == 10);
        Ctx.set_pos(30, 40);
        Ctx.pop_state();
        CHECK(Ctx.StateStack.empty());
        CHECK(Ctx.get_pos_h() == 10 && Ctx.get_pos_v() == 20);

        // attribute stack round-trip.
        const TextRenderAttributes OriginalDefault{0x11223344};
        const TextRenderAttributes Current{0xAABBCCDD};
        Ctx.set_default_attributes(OriginalDefault);
        Ctx.set_current_attributes(Current);
        Ctx.push_default_attributes();
        CHECK(Ctx.AttrStack.size() == 1);
        Ctx.set_current_attributes(TextRenderAttributes{0x55667788});
        CHECK(Ctx.get_default_attributes().Packed == Current.Packed);
        Ctx.pop_default_attributes();
        CHECK(Ctx.AttrStack.empty());
        CHECK(Ctx.get_default_attributes().Packed == OriginalDefault.Packed);
        CHECK(Ctx.get_current_attributes().Packed == 0x55667788);

        // clip rect through the virtual interface (RECT is fixed-width in the shim).
        RECT R = { 1, 2, 300, 400 };
        Ctx.set_clip_rect(R);
        RECT Out = {};
        Ctx.get_clip_rect(Out);
        CHECK(std::memcmp(&Out, &R, sizeof(RECT)) == 0);
    }

    // The production wire for a fixed node set: byte-identical on every host width.
    // Captured from the i686 run (native-binary-rdl's golden covers types 1/2/4/5/6
    // too; this list adds a second TRA mask value and a TextPtrNode with a nested
    // RDLRefNode, i.e. the same record set produced through a different path).
    const unsigned char GWireBytes[] = {
        // TRA (packed 0x11223344, mask 0xFFFFFFFF): header 8 + payload 8
        1,0,0,0, 8,0,0,0, 0x44,0x33,0x22,0x11, 0xFF,0xFF,0xFF,0xFF,
        // TEXTPTR "A<U+1F680>" (3 UTF-16 units + terminator = 8)
        2,0,0,0, 8,0,0,0, 0x41,0x00,0x3D,0xD8,0x80,0xDE,0x00,0x00,
        // STYLE 7 (one word payload)
        6,0,0,0, 2,0,0,0, 0x07,0x00,
        // PARA (zero length, skipped on read)
        5,0,0,0, 0,0,0,0
    };

    void ProbeWire()
    {
        const std::string Golden(reinterpret_cast<const char*>(GWireBytes), sizeof(GWireBytes));

        RenderDisplayList Source;
        TextRenderAttributes Attrs; Attrs.Packed = 0x11223344;
        TRANode Tra; Tra.set_attributes(Attrs, 0xFFFFFFFFu);
        const wchar_t Borrowed[] = { L'A', wchar_t(0x1F680), L'Z' };
        TextPtrNode Ptr(Borrowed, 2); // 2 code points: 'A' + U+1F680 (3 UTF-16 units)
        StyleNode Style(7);
        ParagraphNode Para;
        InsertRdlCloneBefore(Source, Source.NodeList, &Tra);
        InsertRdlCloneBefore(Source, Source.NodeList, &Ptr);
        InsertRdlCloneBefore(Source, Source.NodeList, &Style);
        InsertRdlCloneBefore(Source, Source.NodeList, &Para);

        // An RDLRefNode flattens to the referenced list's bytes: same wire either way.
        RenderDisplayList Nested;
        RDLRefNode Ref(Source);
        InsertRdlCloneBefore(Nested, Nested.NodeList, &Ref);

        BinaryRDLWriter Writer;
        std::vector<char> Out(Golden.size() + 2, '\x5A');
        unsigned int Written = 999;
        CHECK(Writer.write_buffer(Source, Out.data() + 1, Golden.size(), Written));
        CHECK(Written == Golden.size());
        CHECK(std::memcmp(Out.data() + 1, Golden.data(), Golden.size()) == 0);
        CHECK(Out.front() == '\x5A' && Out.back() == '\x5A');

        std::vector<char> Flat(Golden.size() + 2, '\x5A');
        Written = 999;
        CHECK(Writer.write_buffer(Nested, Flat.data() + 1, Golden.size(), Written));
        CHECK(Written == Golden.size());
        CHECK(std::memcmp(Flat.data() + 1, Golden.data(), Golden.size()) == 0);

        // Read it back.
        BinaryRDLReader Reader;
        RenderDisplayList Decoded;
        CHECK(Reader.read_buffer(Decoded, Golden.data(), Golden.size()));
        CHECK(Decoded.Count == 3); // zero-length PARA skipped (retail)
        std::wstring Text;
        for (const FRdlListNode* C = Decoded.NodeList->Next; C != Decoded.NodeList; C = C->Next)
            if (const TextNode* T = C->Node->operator const TextNode*())
                Text += T->get_text();
        const wchar_t Expected[] = { L'A', wchar_t(0x1F680) };
        CHECK(Text == std::wstring(Expected, 2));
    }
}

int main()
{
    ProbeLayout();
    ProbeRdlList();
    ProbeTrcStacks();
    ProbeWire();
    std::printf("checks=%d failures=%d\n", Checks, Failures);
    return Failures ? 1 : 0;
}
