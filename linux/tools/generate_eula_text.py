#!/usr/bin/env python3
"""Convert the existing RTF license to UTF-8 using GNU UnRTF's HTML output.

UnRTF's plain-text writer does not consistently emit UTF-8. Its HTML writer
uses character references, which Python's HTML parser can decode explicitly.
Only body text is retained; font metadata, images and document properties are
not license text. No RTF parser or proprietary executable is embedded here.
"""
import argparse
import html
from html.parser import HTMLParser
from pathlib import Path
import re
import subprocess


class BodyText(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=False)
        self.body = False
        self.seen_body = False
        self.parts = []

    def handle_starttag(self, tag, attrs):
        if tag == 'body':
            self.body = self.seen_body = True
        elif self.body and tag in ('br', 'p', 'div', 'tr', 'li'):
            self.parts.append('\n')
        elif self.body and tag == 'td':
            self.parts.append('\t')

    def handle_endtag(self, tag):
        if tag == 'body':
            self.body = False
        elif self.body and tag in ('p', 'div', 'tr', 'li'):
            self.parts.append('\n')

    def handle_data(self, data):
        if self.body:
            self.parts.append(data)

    def handle_entityref(self, name):
        value = html.unescape('&' + name + ';')
        if value == '&' + name + ';':
            raise ValueError('unknown HTML character reference: ' + name)
        self.handle_data(value)

    def handle_charref(self, name):
        number = int(name[1:], 16) if name.lower().startswith('x') else int(name)
        # Retain UTF-16 surrogate references until the final explicit pair
        # decoding; HTML's usual replacement would lose supplementary text.
        self.handle_data(chr(number))


def convert(source, executable):
    data = Path(source).read_bytes()
    if not data.lstrip().startswith(b'{\\rtf'):
        raise ValueError('license input is not RTF')
    result = subprocess.run([str(executable), '--html', '--nopict', str(Path(source).resolve())],
                            capture_output=True, check=True, timeout=60)
    parser = BodyText()
    parser.feed(result.stdout.decode('utf-8'))
    parser.close()
    if not parser.seen_body:
        raise ValueError('UnRTF produced no HTML body')
    text = ''.join(parser.parts).encode('utf-16le', 'surrogatepass').decode('utf-16le')
    text = re.sub(r'\n[ \t]*\n(?:[ \t]*\n)+', '\n\n', text).strip()
    if not text or '\0' in text:
        raise ValueError('empty or invalid license text')
    return text + '\n'


def main():
    arguments = argparse.ArgumentParser(description=__doc__)
    arguments.add_argument('--input', type=Path, required=True)
    arguments.add_argument('--output', type=Path, required=True)
    arguments.add_argument('--unrtf', type=Path, required=True)
    args = arguments.parse_args()
    text = convert(args.input, args.unrtf)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(text, encoding='utf-8')


if __name__ == '__main__':
    main()
