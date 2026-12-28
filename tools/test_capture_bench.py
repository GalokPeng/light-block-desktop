"""Run after the local native build. Report timings as JSON Lines."""
import argparse
import os
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--mixed", action="store_true", help="Exercise magnifier, masking, multiply, curves, erase and badges together")
    parser.add_argument("--full", action="store_true", help="Force full recomposition on every move")
    parser.add_argument("--runs", type=int, default=1, choices=range(1, 11))
    args = parser.parse_args()
    build = ROOT / "build"
    toolchain = Path(os.environ.get("LIGHTBLOCK_COMPILER_ROOT", build / "native-toolchain/Compiler"))
    objects = [build / (source.stem + ".o") for source in sorted((ROOT / "src").glob("*.cpp"))]
    objects.extend(build / ("qr_" + source.stem + ".o") for source in sorted((ROOT / "third_party/quirc").glob("*.c")))
    libraries = ("user32 gdi32 shell32 comctl32 shlwapi dwmapi ole32 oleaut32 windowscodecs uuid "
                 "mfuuid propsys msimg32 comdlg32 psapi advapi32 winhttp bcrypt runtimeobject gdiplus").split()
    with tempfile.TemporaryDirectory(prefix="capture-bench-", dir=build) as temp:
        probe = Path(temp) / "bench.exe"
        subprocess.run([toolchain / "bin/clang++.exe", "--target=x86_64-w64-mingw32", "-DUNICODE", "-D_UNICODE",
                        "-DWINVER=0x0A00", "-D_WIN32_WINNT=0x0A00", "-std=c++23", "-Os", "-static", "-municode",
                        "-I", build, ROOT / "native/tests/capture_bench.cpp", *objects,
                        *["-l" + lib for lib in libraries], "-o", probe], check=True)
        output = Path(temp) / "samples.jsonl"
        for _ in range(args.runs):
            result = subprocess.run([probe, output, ("mixed-full" if args.full else "mixed") if args.mixed else "full" if args.full else "incremental"], timeout=120)
            rows = [json.loads(line) for line in output.read_text(encoding="utf-8").splitlines()]
            if result.returncode or len(rows) != 4 or any(row["frames"] != 120 for row in rows):
                raise RuntimeError(f"Capture benchmark failed ({result.returncode}), got {rows!r}.")
            for row in rows:
                print(json.dumps(row))


if __name__ == "__main__":
    main()
