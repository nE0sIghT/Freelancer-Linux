#!/usr/bin/env python3
"""frc2flres.py — native Freelancer Text Strings Revision converter.

Compiles FRC 1.11 text sources (.frc; Jason Hood; spec: external/frc_readme.txt
blob 84184f4204d420913de999a7178fffb0dc3d3df7 of
FLHDE/freelancer-text-strings-revision@ab65087e4efcf7ec95d7ae4471331f0cfc82f8f3)
directly into the native FLRES001 resource-pack container implemented by
fl_port::write_resource_pack (source 90fde958b3fd6bc568a8608b220770d0d0c91316,
linux/src/resource_pack.cpp). No Windows FRC, no PE DLL.

Container conventions (fixed by the native readers plus the metadata of the
installed vanilla packs):
  S   -> type 6 (RT_STRING), numeric name (low16(id) >> 4) + 1, language 1033,
         codepage 1252, payload = complete 16-slot block: each slot u16LE count
         followed by that many UTF-16LE units.
  S~  -> same blocks; the slot string itself is the RDL document
         <RDL><PUSH/>...<PARA/><POP/></RDL> with no BOM/XML declaration.
  H   -> type 23, numeric name low16(id), language 1033, codepage 1252,
         payload = UTF-16LE BOM + '<?xml version="1.0" encoding="UTF-16"?>' +
         <RDL><PUSH/>...<PARA/><POP/></RDL>  (convention read from the installed
         vanilla infocards.flres metadata).
  H~  -> type 23, raw UTF-16LE text payload, no BOM/wrapper (FRC readme).

English only: an L command with a language other than 1033 is a hard error.
Constructs that are not implemented exactly fail loudly; text is never
silently altered. Overlaying onto an original .flres preserves every entry
(block slots) that the .frc does not define.

Usage:
  python3 frc2flres.py INPUT.frc OUTPUT.flres [--original ORIG.flres]
                       [--expect-module N] [-q]
"""

import argparse
import re
import struct
import sys

LANG_ENUS = 1033
CODEPAGE = 1252
RT_STRING = 6
RT_RDL = 23
MAGIC = b"FLRES001"
NAMED_BIT = 0x80000000
XML_DECL = '<?xml version="1.0" encoding="UTF-16"?>'

SINGLE_COLORS = {  # FRC readme table, #RRGGBB
    "z": "000000", "r": "FF0000", "g": "00FF00", "b": "0000FF",
    "c": "00FFFF", "m": "FF00FF", "y": "FFFF00", "w": "FFFFFF",
}
NAMED_COLORS = {  # FRC readme table, case-sensitive
    "Gray": "808080", "Blue": "4848E0", "Green": "3BBF1D", "Aqua": "87C3E0",
    "Red": "BF1D1D", "Fuchsia": "8800C2", "Yellow": "F5EA52", "White": "FFFFFF",
}
SCALE_PREFIX = {"d": "40", "h": "80", "l": "C0"}  # replace FF channels (readme)

# \digit -> Unicode sub/superscript code points (readme semantics, confirmed by
# the corpus pattern "10\f09²\4": literal U+00B2 superscript-two from CP1252
# beside \4 -> U+2074; CP1252 already has ¹²³, hence their special \digit form
# is subscript U+2081/2082/2083, and 0,4-9 map to superscript U+2070,2074-2079).
DIGIT_CHARS = {
    "1": "\u2081", "2": "\u2082", "3": "\u2083",
    "0": "\u2070", "4": "\u2074", "5": "\u2075", "6": "\u2076",
    "7": "\u2077", "8": "\u2078", "9": "\u2079",
}


class FrcError(Exception):
    pass


# ---------------------------------------------------------------- frc parsing

def decode_source(raw):
    if raw[:2] == b"\xff\xfe":
        return raw[2:].decode("utf-16-le")
    if raw[:2] == b"\xfe\xff":
        return raw[2:].decode("utf-16-be")
    if len(raw) >= 2 and raw[1] == 0:
        return raw.decode("utf-16-le")  # FRC rule: zero second byte -> UTF-16
    return raw.decode("cp1252")


def strip_comment(line):
    # A ';' starts a comment only after a space or tab (FRC readme).
    m = re.search(r"[ \t];", line)
    return line[:m.start()] if m else line


def merge_lines(chunks):
    """Physical text lines -> one logical string.
    Leading space is ignored; tabs within the text become two spaces (FRC
    readme). Trailing '\\' is consumed (continuation, no break). A trailing
    space also continues but is preserved. Otherwise a newline separates.
    Comments are stripped before these rules apply."""
    parts = []
    for raw in chunks:
        line = strip_comment(raw)
        stripped = line.lstrip(" \t")
        if line.startswith("\\"):  # quoted leading space survives lstrip
            stripped = line
        line = stripped.replace("\t", "  ")
        join = False
        if line.endswith("\\"):
            line = line[:-1]
            join = True
        elif line.endswith(" "):
            join = True
        parts.append((line, join))
    logical = ""
    for idx, (seg, join) in enumerate(parts):
        logical += seg
        if idx != len(parts) - 1 and not join:
            logical += "\n"
    return logical


def parse_color(tail):
    m = re.match(r"[0-9A-F]{6}", tail)
    if m:
        return m.group(0), 6
    for name, hexv in NAMED_COLORS.items():
        if tail.startswith(name):
            return hexv, len(name)
    if tail[:1] in SCALE_PREFIX and tail[1:2] in SINGLE_COLORS:
        base = SINGLE_COLORS[tail[1]]
        scaled = "".join(SCALE_PREFIX[tail[0]] if pair == "FF" else pair
                         for pair in re.findall("..", base))
        return scaled, 2
    if tail[:1] in SINGLE_COLORS:
        return SINGLE_COLORS[tail[0]], 1
    raise FrcError(f"cannot parse FRC color token at {tail[:10]!r}")


def process_plain(logical):
    """Plain RT_STRING text. LF passes through. Formatting escapes
    (\\b\\B\\c\\C\\f\\F\\h\\i\\I\\l\\m\\r\\u\\U) cannot exist in a plain
    string and are a hard error; \\digit yields Unicode sub/superscript."""
    out = []
    terminated = False
    k = 0
    while k < len(logical):
        ch = logical[k]
        if ch != "\\":
            out.append(ch)
            k += 1
            continue
        if k + 1 >= len(logical):
            raise FrcError("text ends with a lone backslash")
        nx = logical[k + 1]
        k += 2
        if nx == ".":
            terminated = True
            break
        if nx == "n":
            out.append("\n")
            continue
        if nx == "x":
            m = re.match(r"[0-9A-Fa-f]{4}", logical[k:k + 4])
            if not m:
                raise FrcError(f"bad \\x escape at {logical[k:k+10]!r}")
            out.append(chr(int(m.group(0), 16)))
            k += 4
            continue
        if nx in "0123456789":
            out.append(DIGIT_CHARS[nx])
            continue
        if nx in "bBiIcCfFhLuUlL":
            raise FrcError(
                f"RDL-only escape \\{nx} in a plain S entry is unsupported")
        out.append(nx)  # quote rule
    text = "".join(out)
    if not terminated:
        text = text.rstrip(" \t")
    return text


def process_rdl(logical):
    """RDL body -> element list [(kind, data)]; kind in
    TEXT/TRA/POS/JUST/PARA. Consecutive pending TRA toggles merge into one
    element. Text accumulated before a formatting directive is flushed first,
    so A\\bB\\BC yields <TEXT>A</TEXT><TRA bold="true"/><TEXT>B</TEXT>
    <TRA bold="false"/>: formatting never retroactively covers earlier text."""
    elements = []
    text = []
    pending = []  # ("TRA", {attrs}) awaiting the next text run
    terminated = False

    def flush_text():
        if text:
            joined = "".join(text)
            esc = (joined.replace("&", "&amp;").replace("<", "&lt;")
                   .replace(">", "&gt;"))
            elements.append(("TEXT", esc))
            text.clear()

    def flush_pending():
        while pending and pending[0][0] == "TRA":
            attrs = {}
            while pending and pending[0][0] == "TRA":
                attrs.update(pending.pop(0)[1])
            elements.append(("TRA", " ".join(f'{k2}="{v}"' for k2, v in attrs.items())))

    def add_text(s):
        # Pending formatting applies to the text that follows it: emit pending
        # elements before starting the new run.
        flush_pending()
        text.append(s)

    def para():
        flush_text()
        flush_pending()  # formatting pending at a paragraph break ends there
        elements.append(("PARA", ""))

    k = 0
    while k < len(logical):
        ch = logical[k]
        if ch == "\n":
            para()
            k += 1
            continue
        if ch != "\\":
            add_text(ch)
            k += 1
            continue
        if k + 1 >= len(logical):
            raise FrcError("text ends with a lone backslash")
        nx = logical[k + 1]
        k += 2
        if nx == ".":
            terminated = True
            break
        if nx == "n":
            para()
        elif nx == "b":
            flush_text(); pending.append(("TRA", {"bold": "true"}))
        elif nx == "B":
            flush_text(); pending.append(("TRA", {"bold": "false"}))
        elif nx == "i":
            flush_text(); pending.append(("TRA", {"italic": "true"}))
        elif nx == "I":
            flush_text(); pending.append(("TRA", {"italic": "false"}))
        elif nx == "u":
            flush_text(); pending.append(("TRA", {"underline": "true"}))
        elif nx == "U":
            flush_text(); pending.append(("TRA", {"underline": "false"}))
        elif nx == "C":
            flush_text(); pending.append(("TRA", {"color": "default"}))
        elif nx == "F":
            flush_text(); pending.append(("TRA", {"font": "default"}))
        elif nx == "c":
            hexv, consumed = parse_color(logical[k:])
            k += consumed
            flush_text(); pending.append(("TRA", {"color": f"#{hexv}"}))
        elif nx == "f":
            m = re.match(r"\d{1,2}", logical[k:k + 2])
            if not m:
                raise FrcError(f"\\f needs one or two font digits at {logical[k:k+8]!r}")
            k += m.end()
            flush_text(); pending.append(("TRA", {"font": m.group(0)}))
        elif nx == "h":
            m = re.match(r"\d{1,3}", logical[k:k + 3])
            if not m:
                raise FrcError(f"\\h needs one to three digits at {logical[k:k+8]!r}")
            k += m.end()
            flush_text(); flush_pending()
            elements.append(("POS", f'h="{int(m.group(0))}" relH="true"'))
        elif nx in "0123456789":
            add_text(DIGIT_CHARS[nx])
        elif nx == "l":
            flush_text(); flush_pending()
            elements.append(("JUST", 'loc="l"'))
        elif nx == "m":
            flush_text(); flush_pending()
            elements.append(("JUST", 'loc="c"'))
        elif nx == "r":
            flush_text(); flush_pending()
            elements.append(("JUST", 'loc="r"'))
        elif nx == "<":
            raise FrcError("raw RDL passthrough (\\<) is unsupported")
        elif nx == "x":
            m = re.match(r"[0-9A-Fa-f]{4}", logical[k:k + 4])
            if not m:
                raise FrcError(f"bad \\x escape at {logical[k:k+10]!r}")
            add_text(chr(int(m.group(0), 16)))
            k += 4
        else:
            add_text(nx)  # quote rule
    flush_text()
    if elements and elements[-1][0] == "PARA":
        pass
    elif not terminated:
        elements.append(("PARA", ""))
    return elements


def render_rdl(elements):
    body = []
    for kind, data in elements:
        if kind == "PARA":
            body.append("<PARA/>")
        elif kind == "TEXT":
            body.append(f"<TEXT>{data}</TEXT>")
        elif kind == "TRA":
            body.append(f"<TRA {data}/>" if data else "<TRA/>")
        elif kind == "POS":
            body.append(f"<POS {data}/>")
        elif kind == "JUST":
            body.append(f"<JUST {data}/>")
    return "<RDL><PUSH/>" + "".join(body) + "<POP/></RDL>"


def parse_frc(path):
    raw = open(path, "rb").read()
    text = decode_source(raw)
    lines = text.split("\n")
    lines = [l[:-1] if l.endswith("\r") else l for l in lines]
    strings = {}      # low16 -> plain str
    rdl_strings = {}  # low16 -> RDL doc (S~)
    rdls = {}         # low16 -> RDL doc (H)
    h_plain = {}      # low16 -> raw text (H~)
    id_bases = set()
    seen = set()
    i, n = 0, len(lines)
    while i < n:
        line = lines[i]
        if not line.strip():
            i += 1
            continue
        if line.startswith(";+"):
            j = i + 1
            while j < n and not lines[j].startswith("; -".replace(" ", "")):
                j += 1
            if j >= n:
                raise FrcError(f"line {i+1}: unterminated block comment")
            i = j + 1
            continue
        if line and not line[0].isspace():
            m = re.match(r"^([LSH])\s+(\d+)(?:\s+(~)(?=[ \t]|$))?(?:[ \t]+(.*))?$", line)
            if not m:
                raise FrcError(f"line {i+1}: malformed command: {line!r}")
            cmd, id_str, tilde, rest = m.group(1), m.group(2), m.group(3), m.group(4) or ""
            ident = int(id_str)
            if ident > 0xFFFFFFFF:
                raise FrcError(f"line {i+1}: id out of range: {id_str}")
            if cmd == "L":
                if rest or tilde:
                    raise FrcError(f"line {i+1}: unexpected text after language id")
                value = ident
                if value != LANG_ENUS:
                    raise FrcError(f"line {i+1}: language {value} not supported (English only)")
                i += 1
                continue
            low16 = ident & 0xFFFF
            id_bases.add(ident >> 16)
            if low16 in seen:
                raise FrcError(f"line {i+1}: duplicate id {low16} (S and H share one namespace)")
            seen.add(low16)
            chunks = [rest] if rest else []
            j = i + 1
            while j < n:
                nxt = lines[j]
                if nxt and not nxt[0].isspace():
                    break
                chunks.append(nxt)
                j += 1
            while chunks and not chunks[-1].strip():
                chunks.pop()
            while chunks and not chunks[0].strip():
                chunks.pop(0)
            logical = merge_lines(chunks)
            if cmd == "S" and tilde:
                rdl_strings[low16] = render_rdl(process_rdl(logical))
            elif cmd == "S":
                strings[low16] = process_plain(logical)
            elif cmd == "H" and tilde:
                h_plain[low16] = logical
            else:
                rdls[low16] = render_rdl(process_rdl(logical))
            i = j
            continue
        raise FrcError(f"line {i+1}: indented line outside any command: {line!r}")
    return strings, rdl_strings, rdls, h_plain, id_bases


# ---------------------------------------------------------- flres containers

def u16(text):
    enc = text.encode("utf-16-le")
    return len(enc) // 2, enc


def decode_u16_units(data):
    if len(data) % 2:
        raise FrcError("odd-sized UTF-16 data")
    return data.decode("utf-16-le")


def string_block_payload(slots):
    """slots: list of 16 str -> standard RT_STRING body."""
    out = bytearray()
    for s in slots:
        n_units, enc = u16(s)
        out += struct.pack("<H", n_units) + enc
    return bytes(out)


def parse_string_block_payload(data, block_id):
    slots = []
    off = 0
    while off + 2 <= len(data) and len(slots) < 16:
        (count,) = struct.unpack_from("<H", data, off)
        off += 2
        if count * 2 > len(data) - off:
            raise FrcError(f"block {block_id}: truncated string slot {len(slots)}")
        slots.append(decode_u16_units(data[off:off + count * 2]))
        off += count * 2
    if off != len(data):
        raise FrcError(f"block {block_id}: {len(data) - off} trailing bytes in payload")
    if len(slots) < 16:
        slots += [""] * (16 - len(slots))
    return slots


def ident_encode(out, ident):
    if isinstance(ident, tuple) and ident[0] == "num":
        value = ident[1]
        if value & NAMED_BIT:
            raise FrcError(f"numeric id {value} has the named bit set")
        out += struct.pack("<I", value)
    else:
        name = ident[1] if isinstance(ident, tuple) else ident
        if len(name) > 0xFFFF:
            raise FrcError("resource name too long")
        out += struct.pack("<I", NAMED_BIT | len(name))
        for ch in name:
            out += struct.pack("<H", ord(ch))


def ident_decode(data, offset, remaining):
    (value,) = struct.unpack_from("<I", data, offset)
    offset += 4
    if not (value & NAMED_BIT):
        return ("num", value), offset
    length = value & ~NAMED_BIT
    if length > 0xFFFF or length * 2 > remaining - offset:
        raise FrcError("invalid resource name length")
    units = [struct.unpack_from("<H", data, offset + 2 * i)[0] for i in range(length)]
    return ("str", "".join(chr(u) for u in units)), offset + 2 * length


def write_flres(path, entries):
    out = bytearray(MAGIC)
    out += struct.pack("<I", len(entries))
    for type_id, name_id, lang, codepage, payload in entries:
        ident_encode(out, type_id)
        ident_encode(out, name_id)
        out += struct.pack("<H", lang) + struct.pack("<I", codepage)
        out += struct.pack("<I", len(payload)) + payload
    with open(path, "wb") as f:
        f.write(out)


def read_flres(path):
    data = open(path, "rb").read()
    if data[:8] != MAGIC:
        raise FrcError("invalid resource pack header")
    off = 8
    (count,) = struct.unpack_from("<I", data, off)
    off += 4
    remaining = len(data) - 8
    if count > remaining // 18:  # same guard as the native reader
        raise FrcError("invalid resource count")
    entries = []
    for _ in range(count):
        type_id, off = ident_decode(data, off, len(data))
        name_id, off = ident_decode(data, off, len(data))
        if off + 2 + 4 + 4 > len(data):
            raise FrcError("truncated resource pack")
        (lang,) = struct.unpack_from("<H", data, off)
        off += 2
        (codepage,) = struct.unpack_from("<I", data, off)
        off += 4
        (size,) = struct.unpack_from("<I", data, off)
        off += 4
        if size > len(data) - off:
            raise FrcError("invalid resource payload size")
        entries.append((type_id, name_id, lang, codepage, data[off:off + size]))
        off += size
    if off != len(data):
        raise FrcError("trailing resource pack bytes")
    return entries


# ------------------------------------------------------------------ building

def build_entries(strings, rdl_strings, rdls, h_plain, original=None):
    """Return entries; overlay onto original when provided (English 1033
    type 6/23 entries replaced in place, everything else preserved verbatim)."""
    frc_blocks = {}  # block_id -> {slot: text}
    for ident, text in list(strings.items()) + list(rdl_strings.items()):
        frc_blocks.setdefault((ident >> 4) + 1, {})[ident & 0xF] = text

    new_23 = {}
    for ident, doc in rdls.items():
        payload = b"\xff\xfe" + (XML_DECL + doc).encode("utf-16-le")
        new_23[ident] = payload
    for ident, text in h_plain.items():
        new_23[ident] = text.encode("utf-16-le")

    if original is None:
        entries = []
        for block_id in sorted(frc_blocks):
            slots = [""] * 16
            for slot, text in frc_blocks[block_id].items():
                slots[slot] = text
            entries.append((("num", RT_STRING), ("num", block_id),
                            LANG_ENUS, CODEPAGE, string_block_payload(slots)))
        for name in sorted(new_23):
            entries.append((("num", RT_RDL), ("num", name),
                            LANG_ENUS, CODEPAGE, new_23[name]))
        return entries, 0, len(new_23)

    entries = []
    replaced_blocks, replaced_rdl = 0, 0
    used_blocks, used_rdl = set(), set()
    for type_id, name_id, lang, codepage, payload in original:
        if (type_id == ("num", RT_STRING) and lang == LANG_ENUS
                and name_id[0] == "num" and name_id[1] in frc_blocks):
            block_id = name_id[1]
            slots = parse_string_block_payload(payload, block_id)
            for slot, text in frc_blocks[block_id].items():
                slots[slot] = text
            entries.append((type_id, name_id, lang, CODEPAGE,
                            string_block_payload(slots)))
            used_blocks.add(block_id)
            replaced_blocks += 1
            continue
        if (type_id == ("num", RT_RDL) and lang == LANG_ENUS
                and name_id[0] == "num" and name_id[1] in new_23):
            entries.append((type_id, name_id, lang, CODEPAGE, new_23[name_id[1]]))
            used_rdl.add(name_id[1])
            replaced_rdl += 1
            continue
        entries.append((type_id, name_id, lang, codepage, payload))
    for block_id in sorted(set(frc_blocks) - used_blocks):
        slots = [""] * 16
        for slot, text in frc_blocks[block_id].items():
            slots[slot] = text
        entries.append((("num", RT_STRING), ("num", block_id),
                        LANG_ENUS, CODEPAGE, string_block_payload(slots)))
    for name in sorted(set(new_23) - used_rdl):
        entries.append((("num", RT_RDL), ("num", name),
                        LANG_ENUS, CODEPAGE, new_23[name]))
    return entries, replaced_blocks + replaced_rdl, (
        len(frc_blocks) - len(used_blocks)) + (len(new_23) - len(used_rdl))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("input", help="input .frc file")
    ap.add_argument("output", help="output .flres file")
    ap.add_argument("--original", help="original vanilla .flres to overlay onto")
    ap.add_argument("--expect-module", type=int, metavar="N",
                    help="assert every id's high 16 bits are 0 or N")
    ap.add_argument("-q", "--quiet", action="store_true")
    args = ap.parse_args(argv)

    strings, rdl_strings, rdls, h_plain, bases = parse_frc(args.input)
    if args.expect_module is not None:
        bad = {b for b in bases if b not in (0, args.expect_module)}
        if bad:
            raise FrcError(f"id high-bases {sorted(bad)} incompatible with module "
                           f"{args.expect_module}")
    original = read_flres(args.original) if args.original else None
    entries, replaced, appended = build_entries(
        strings, rdl_strings, rdls, h_plain, original)
    write_flres(args.output, entries)
    written = read_flres(args.output)  # read back = integrity check
    if len(written) != len(entries):
        raise FrcError("post-write verification failed")

    if not args.quiet:
        blocks = sum(1 for e in entries if e[0] == ("num", RT_STRING))
        rdl_entries = sum(1 for e in entries if e[0] == ("num", RT_RDL))
        total_bytes = sum(len(e[4]) for e in entries)
        print(f"{args.input} -> {args.output}", file=sys.stderr)
        print(f"  S plain={len(strings)} S~= {len(rdl_strings)} H={len(rdls)} "
              f"H~={len(h_plain)}", file=sys.stderr)
        print(f"  container: {len(entries)} entries ({blocks} RT_STRING blocks, "
              f"{rdl_entries} RDL), {total_bytes} payload bytes", file=sys.stderr)
        if original:
            print(f"  overlay: replaced {replaced}, appended "
                  f"{appended}, preserved everything else", file=sys.stderr)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except FrcError as err:
        print(f"frc2flres: error: {err}", file=sys.stderr)
        sys.exit(1)
