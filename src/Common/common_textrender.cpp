// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

// Device-independent rich-text context state. DeviceTRC and font rendering are
// implemented in common_textrender_devicetr.cpp.

#include "common_text.h"
#include "common_text_internal.h"
#include "common_misc.h" // safe_strcpy (SetStandardFont)
#include "dacom.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <map>
#include <new>
#include <string>
#include <deque>
#include <list>
#include <vector>
#include <windows.h>

// ============================================================================
// TextRenderContext — base class. Virtual device interface.
// Most getters/setters are simple field access. State stack uses linked lists.
// ============================================================================

TextRenderContext::TextRenderContext()
    : CurrentAttrs()
    , Unused20(0)
    , DefaultAttrs()
    , Unused28(0)
{
    // .text:06327380. Both lists start empty (operator new(0x28) / operator new(0x10) self-linked
    // heads, size 0 -- the std::list default constructors), then the vftable, then CurrentAttrs
    // and DefaultAttrs from DAT_0640957c, then +0x30/+0x2c/+0x38/+0x34 = 0. Retail never writes
    // +0x20 or +0x28 (left as heap/stack garbage); the port zeroes them, deterministic.
    DefaultAttrs.Packed = GDefaultTextAttribsPacked;
    CurrentAttrs.Packed = GDefaultTextAttribsPacked;
    PosH = 0;
    PosV = 0;
    OriginH = 0;
    OriginV = 0;
}

TextRenderContext::TextRenderContext(const TextRenderContext& Other)
    : StateStack(Other.StateStack)
    , AttrStack(Other.AttrStack)
    , CurrentAttrs(Other.CurrentAttrs)
    , Unused20(0)
    , DefaultAttrs(Other.DefaultAttrs)
    , Unused28(0)
{
    // .text:06324e90. New state list with Other's nodes copied in order (FUN_0632c3a0 = range
    // insert over [Other.begin, Other.end) before the new head; FUN_0632d510 is the State copy),
    // then the same for the attribute list (FUN_0632c420, element copy FUN_0630cd00), then
    // +0x1c/+0x24/+0x2c/+0x30/+0x34/+0x38. +0x20 and +0x28 are not copied (zeroed here).
    PosV = Other.PosV;
    PosH = Other.PosH;
    OriginV = Other.OriginV;
    OriginH = Other.OriginH;
}

TextRenderContext& TextRenderContext::operator=(const TextRenderContext& Other)
{
    // .text:06324f60. Retail runs VC6 list::operator= on each list (skipped when this list IS
    // Other's: CMP EBX,EDX at 06324f71 / 06324ff4): assign over the common prefix, then erase
    // this list's surplus or insert Other's remainder (FUN_0632c3a0 / FUN_0632c420) -- which
    // leaves each list equal to Other's, exactly what std::list::operator= does. Then
    // +0x1c/+0x24/+0x2c/+0x30/+0x34/+0x38; +0x20/+0x28 are left alone. There is no other
    // self-assignment test: on `a = a` both list steps are skipped and the plain copies are
    // no-ops, which std::list's own self-assignment check reproduces.
    StateStack = Other.StateStack;
    AttrStack = Other.AttrStack;
    CurrentAttrs = Other.CurrentAttrs;
    DefaultAttrs = Other.DefaultAttrs;
    PosV = Other.PosV;
    PosH = Other.PosH;
    OriginV = Other.OriginV;
    OriginH = Other.OriginH;
    return *this;
}

TextRenderContext::~TextRenderContext()
{
    // .text:06327c90 (ICF-shared with ~DeviceTRC): erase every attribute node and free its head,
    // then the same for the state list -- the two std::list destructors, in reverse declaration
    // order (AttrStack first), which is retail's order.
}

const TextRenderAttributes& TextRenderContext::get_current_attributes()
{
    // .text:06327470 (ICF-shared with CSteering::GetAxisThrottle): LEA EAX,[ECX+0x1c].
    return CurrentAttrs;
}

const TextRenderAttributes& TextRenderContext::get_default_attributes()
{
    // .text:06327480: size (+0x18) == 0 -> &DefaultAttrs (+0x24); otherwise the FRONT node's
    // value (head->_Next + 8), i.e. the most recently pushed attributes.
    if (AttrStack.size() == 0)
    {
        return DefaultAttrs;
    }
    return AttrStack.front();
}

void TextRenderContext::set_current_attributes(const TextRenderAttributes& Attrs)
{
    // Common.dll.c 0xc74a0: *(this+0x1c) = *(int*)param_1. TextRenderAttributes is a single
    // dword (Packed), so the struct assignment below is identical to retail's raw dword copy.
    CurrentAttrs = Attrs;
}

void TextRenderContext::set_default_attributes(const TextRenderAttributes& Attrs)
{
    // Common.dll.c 0xc74b0: *(this+0x24) = *(int*)param_1 (sibling of set_current_attributes).
    DefaultAttrs = Attrs;
}

void TextRenderContext::push_default_attributes()
{
    // .text:063274c0: a new 0x10-byte node is linked in before head->_Next (push_front), its
    // value copy-constructed from CurrentAttrs (+0x1c) by FUN_0630cd00, then ++size (+0x18).
    // NOTE the name: it pushes the CURRENT attributes; get_default_attributes returns them.
    AttrStack.push_front(CurrentAttrs);
}

void TextRenderContext::pop_default_attributes()
{
    // .text:06327510: unlink head->_Next, free it, --size. No empty check: on an empty stack
    // retail unlinks and frees the head node itself (heap corruption) -- retail UB that is not
    // reproduced; the port leaves an empty stack alone instead (deterministic).
    if (AttrStack.empty())
    {
        return;
    }
    AttrStack.pop_front();
}

void TextRenderContext::clear_default_attributes()
{
    // .text:06327540: from head->_Next until the head, unlink and free each node, --size per
    // node -- std::list::clear.
    AttrStack.clear();
}

void TextRenderContext::set_pos(int H, int V)
{
    // RVA 0xC4E50
    PosH = H;
    PosV = V;
}

void TextRenderContext::set_origin(int H, int V)
{
    // RVA 0xC4E70
    OriginH = H;
    OriginV = V;
}

int TextRenderContext::get_pos_h()
{
    // RVA 0xC75A0
    return PosH;
}

int TextRenderContext::get_pos_v()
{
    // RVA 0xC7580
    return PosV;
}

int TextRenderContext::get_origin_h()
{
    // RVA 0xC75E0
    return OriginH;
}

int TextRenderContext::get_origin_v()
{
    // RVA 0xC75C0
    return OriginV;
}

void TextRenderContext::set_pos_h(int H)
{
    // RVA 0xC75B0
    PosH = H;
}

void TextRenderContext::set_pos_v(int V)
{
    // RVA 0xC7590
    PosV = V;
}

void TextRenderContext::set_origin_h(int H)
{
    // RVA 0xC75F0
    OriginH = H;
}

void TextRenderContext::set_origin_v(int V)
{
    // RVA 0xC75D0
    OriginV = V;
}

void TextRenderContext::push_state()
{
    // .text:06327690: a 0x20-byte State on the stack -- +0x00 CurrentAttrs, +0x08 PosV,
    // +0x0C PosH (+0x04 never written), then get_clip_rect (vtbl+0x24) into +0x10 -- copied by
    // FUN_0632d510 into a new 0x28-byte node linked in before head->_Next (push_front), ++size.
    State Saved;
    Saved.Attributes = CurrentAttrs.Packed;
    Saved.Unused04 = 0; // retail leaves this stack dword unwritten; nothing reads it
    Saved.PosV = PosV;
    Saved.PosH = PosH;
    get_clip_rect(Saved.ClipRect);
    StateStack.push_front(Saved);
}

void TextRenderContext::pop_state()
{
    // .text:06327700: from the FRONT node: CurrentAttrs = +0x00, PosV = +0x08, PosH = +0x0C,
    // set_clip_rect (vtbl+0x20) with +0x10; then unlink and free that node, --size. No empty
    // check in retail: on an empty stack it would restore from the head node's uninitialised
    // payload and free the head itself -- retail UB that is not reproduced; the port leaves an
    // empty stack alone instead (deterministic).
    if (StateStack.empty())
    {
        return;
    }
    const State& Top = StateStack.front();
    CurrentAttrs.Packed = Top.Attributes;
    PosV = Top.PosV;
    PosH = Top.PosH;
    set_clip_rect(Top.ClipRect);
    StateStack.pop_front();
}

void TextRenderContext::reset_to_default()
{
    // .text:06327600. Retail's own leak diagnostic: when the attribute stack is not empty it
    // formats "size %d\n" with the size word (+0x18) into an 0x2000-byte stack buffer
    // (FUN_06306fe0 = _vsnprintf(Buf, 0x2000, Fmt, va), returns Buf) and hands it to
    // OutputDebugStringA. Then every attribute node is erased (the erase is the ICF-folded
    // list<...>::erase, the list at +0x10 is this object's own), and CurrentAttrs is set from
    // the front of the attribute stack if it is still non-empty -- which it never is after the
    // erase loop -- else from DefaultAttrs (+0x24). PosH / PosV are not touched.
    if (AttrStack.size() != 0)
    {
        char Buffer[0x2000];
        _snprintf(Buffer, 0x2000, "size %d\n", (int)AttrStack.size());
        OutputDebugStringA(Buffer);
    }
    AttrStack.clear();
    if (AttrStack.size() == 0)
    {
        CurrentAttrs = DefaultAttrs;
    }
    else
    {
        CurrentAttrs = AttrStack.front();
    }
}

void TextRenderContext::get_state(State& OutState)
{
    // .text:06327410: +0x00 = CurrentAttrs, +0x0C = PosH, +0x08 = PosV, then tail call
    // get_clip_rect (vtbl+0x24) on &OutState.ClipRect (+0x10).
    OutState.Attributes = CurrentAttrs.Packed;
    OutState.PosH = PosH;
    OutState.PosV = PosV;
    get_clip_rect(OutState.ClipRect);
}

void TextRenderContext::set_state(const State& InState)
{
    // .text:06327440: CurrentAttrs = +0x00, PosV = +0x08, PosH = +0x0C, then tail call
    // set_clip_rect (vtbl+0x20) with InState.ClipRect (+0x10).
    CurrentAttrs.Packed = InState.Attributes;
    PosV = InState.PosV;
    PosH = InState.PosH;
    set_clip_rect(InState.ClipRect);
}

// TextRenderContext's eleven device virtuals are pure (_purecall in .rdata:063a3de8).


namespace CmnText
{
    float GRichTextScaleY = 1.0f; // declared in common_text_internal.h (ImageNode reads it)
}
