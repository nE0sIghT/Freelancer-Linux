#!/usr/bin/env python3
"""Launch a staged native client, resolving DATA relative to the caller."""
import os
from pathlib import Path
import sys


def absolute_data(value):
    # Preserve an explicitly empty override for the client's own diagnostic.
    return os.path.abspath(value) if value else value


def main():
    arguments = sys.argv[1:]
    payload = Path(__file__).resolve().parent
    if arguments[:1] == ["--install-data"]:
        installer = payload / "tools" / "install_game_data.py"
        os.execv(sys.executable, [sys.executable, str(installer), *arguments[1:],
                                 "--importer", str(payload / "bin/import-game-resources")])
    index = 0
    while index < len(arguments):
        if arguments[index] == "--data" and index + 1 < len(arguments):
            arguments[index + 1] = absolute_data(arguments[index + 1])
            index += 2
        else:
            if arguments[index].startswith("--data="):
                arguments[index] = "--data=" + absolute_data(arguments[index][7:])
            index += 1
    if "FREELANCER_DATA" in os.environ:
        os.environ["FREELANCER_DATA"] = absolute_data(os.environ["FREELANCER_DATA"])
    executable = payload / "bin" / "freelancer-launcher"
    if not executable.is_file():
        executable = payload / "bin" / "freelancer"
    os.environ["DXVK_WSI_DRIVER"] = "SDL3"
    os.chdir(executable.parent)
    os.execv(executable, [str(executable), *arguments])


if __name__ == "__main__":
    main()
