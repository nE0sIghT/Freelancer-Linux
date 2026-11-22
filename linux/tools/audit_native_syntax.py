#!/usr/bin/env python3
"""Inventory real MSBuild translation units against the current native facade.

This is an audit, not a product build. Missing SDKs and compiler errors are recorded,
never hidden by suppressing assertions or by generating gameplay implementations.
"""
import argparse
import concurrent.futures
import json
import re
from pathlib import Path
import subprocess
import xml.etree.ElementTree as ET


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("projects", nargs="+", type=Path)
    parser.add_argument("--compiler", default="clang++")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    sources = set()
    includes = set()
    module_defines = {}
    for project in args.projects:
        project = project.resolve()
        project_sources = set()
        project_defines = set()
        for item in ET.parse(project).iter():
            if item.tag.rsplit("}", 1)[-1] == "ClCompile" and "Include" in item.attrib:
                source = (project.parent / item.attrib["Include"].replace("\\", "/")).resolve()
                sources.add(source)
                project_sources.add(source)
            if item.tag.rsplit("}", 1)[-1] == "AdditionalIncludeDirectories" and item.text:
                for directory in item.text.split(";"):
                    if directory and "$" not in directory and "%" not in directory:
                        includes.add((project.parent / directory.replace("\\", "/")).resolve())
            if item.tag.rsplit("}", 1)[-1] == "PreprocessorDefinitions" and item.text:
                # Preserve DLL ownership declarations, without pretending to be Windows/MSVC.
                project_defines.update(value for value in item.text.split(";")
                                       if re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*_EXPORTS", value))
        for source in project_sources:
            module_defines.setdefault(source, set()).update(project_defines)

    def check(source):
        command = [args.compiler, "-m32", "-std=c++17", "-fms-extensions", "-fdeclspec",
                   "-fsyntax-only", "-ferror-limit=0", "-Wno-invalid-offsetof",
                   "-I" + str(root / "linux/include"), "-I" + str(root / "src/include"),
                   "-I" + str(root / "src/IVP")]
        command += ["-I" + str(directory) for directory in sorted(includes)] + [str(source)]
        command[1:1] = ["-isystem", str(root / "third_party/directx-headers")]
        command[1:1] = ["-D" + value for value in sorted(module_defines[source])]
        result = subprocess.run(command, text=True, capture_output=True, cwd=root)
        return {"source": str(source.relative_to(root)), "command": command,
                "exit_code": result.returncode, "diagnostics": result.stderr}

    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(check, sorted(sources)))
    passed = sum(result["exit_code"] == 0 for result in results)
    report = {"scope": "syntax only; no linking or runtime equivalence",
              "compiler": subprocess.check_output([args.compiler, "--version"], text=True),
              "total": len(results), "passed": passed, "results": results}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print(f"{passed}/{len(results)} translation units pass; report: {args.output}")
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
