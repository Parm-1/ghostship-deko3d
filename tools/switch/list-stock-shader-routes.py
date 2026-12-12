"""List stock level areas for the Switch shader coverage inventory."""

import argparse
import json
import re
from pathlib import Path


def inventory(root):
    levels = root / "levels"
    definitions = (levels / "level_defines.h").read_text()
    selector = (root / "src/port/mods/BetterLevelSelect.cpp").read_text()
    selector = selector.split("static const LevelSelectEntry entries[] = {", 1)[1].split("\n};", 1)[0]
    rows = re.findall(r"\.levelId\s*=\s*(LEVEL_\w+)", selector)
    routes = []
    for level, directory in re.findall(r'DEFINE_LEVEL\("[^"]*"\s*,\s*(LEVEL_\w+)\s*,\s*\w+\s*,\s*(\w+)', definitions):
        script = levels / directory / "script.c"
        if not script.is_file():
            raise ValueError(f"Missing level script {script}")
        source = re.sub(r"/\*.*?\*/|//[^\n]*", "", script.read_text(), flags=re.S)
        areas = sorted(set(map(int, re.findall(r"\bAREA\s*\(\s*(\d+)\s*,", source))))
        if not areas:
            raise ValueError(f"No literal area indices in {script}")
        routes.extend({"level": level, "directory": directory, "area": area,
                       "selector_row": rows.index(level) if level in rows else None}
                      for area in areas)
    if not routes or len({(r["level"], r["area"]) for r in routes}) != len(routes):
        raise ValueError("Empty or duplicate stock routes")
    return routes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    args = parser.parse_args()
    print(json.dumps(inventory(args.source), indent=2))
