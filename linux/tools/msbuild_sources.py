#!/usr/bin/env python3
"""Emit a project's compile sources in MSBuild declaration order for native CMake.

This imports the source inventory, not Windows compiler flags or binary inputs.
All listed compile entries are retained, as in the native syntax audit.
"""
import json
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

project = Path(sys.argv[1]).resolve()
sources = []
for item in ET.parse(project).iter():
    if item.tag.rsplit('}', 1)[-1] == 'ClCompile' and 'Include' in item.attrib:
        source = (project.parent / item.attrib['Include'].replace('\\', '/')).resolve()
        if not source.is_file():
            raise SystemExit(f'Missing compile source: {source}')
        if source in sources:
            raise SystemExit(f'Duplicate compile source: {source}')
        sources.append(source)
print(json.dumps([str(source) for source in sources]))
