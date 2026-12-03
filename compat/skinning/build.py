"""Build the FGO proxy with the export names and ordinals of the selected Wine DLL."""
import argparse
import re
import subprocess
import tempfile
from pathlib import Path


def read_exports(reader, dll):
    output = subprocess.check_output([reader, "--coff-exports", dll], text=True)
    return re.findall(r"Ordinal: ([0-9]+)\s+Name: (\w+)", output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("toolchain", type=Path, help="LLVM MinGW bin directory")
    parser.add_argument("wine_opengl32", type=Path, help="Wine x86_64-windows/opengl32.dll")
    args = parser.parse_args()
    directory = Path(__file__).resolve().parent
    reader = args.toolchain / "llvm-readobj"
    compiler = args.toolchain / "x86_64-w64-mingw32-clang"

    symbols = read_exports(reader, args.wine_opengl32)
    overrides = {"glDrawElements": "light_DrawElements", "glDrawArrays": "fgo_draw_arrays", "wglGetProcAddress": "fgo_lookup"}
    if not overrides.keys() <= {name for _, name in symbols}:
        raise RuntimeError("Missing required Wine OpenGL exports")

    lines = ["LIBRARY opengl32", "EXPORTS"]
    for ordinal, name in symbols:
        implementation = overrides.get(name, "opengl32real." + name)
        lines.append(f"    {name}={implementation} @{ordinal}")

    with tempfile.TemporaryDirectory(dir=directory) as staging:
        definition = Path(staging) / "opengl32.def"
        definition.write_text("\n".join(lines) + "\n")
        target = Path(staging) / "opengl32.dll"
        subprocess.run([compiler, "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-Wl,--no-insert-timestamp", directory / "skinning.c",
                        definition, "-o", target], check=True)
        if read_exports(reader, target) != symbols:
            raise RuntimeError("Forwarding library export mismatch")
        target.replace(directory / target.name)
    print(f"Built opengl32.dll with {len(symbols)} matching export names and ordinals")


if __name__ == "__main__":
    main()
