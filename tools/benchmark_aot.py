#!/usr/bin/env python3
"""Compare equivalent Jau native and GCC/Clang C++ kernels on Linux x86-64."""
import argparse
import pathlib
import statistics
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jauc", required=True, type=pathlib.Path)
    parser.add_argument("--cxx", default="c++")
    parser.add_argument("--iterations", default=20_000_000, type=int)
    parser.add_argument("--samples", default=7, type=int)
    args = parser.parse_args()
    if not 1 <= args.iterations <= 500_000_000 or args.samples < 3:
        parser.error("iterations must be 1..500000000; samples must be at least 3")
    def run(*cmd):
        subprocess.run([str(x) for x in cmd], check=True, stdout=subprocess.DEVNULL)
    with tempfile.TemporaryDirectory(prefix="jau-bench-") as temp:
        work = pathlib.Path(temp)
        source = ROOT / "tests/aot_abi.jau"
        harness = ROOT / "tests/benchmark_aot.cpp"
        run(args.jauc.resolve(), "header", source, "--target", "linux-x86_64", "-o", work / "jau_abi.h")
        programs = {}
        for level in range(4):
            obj, exe = work / f"o{level}.o", work / f"o{level}"
            run(args.jauc.resolve(), "obj", source, "--target", "linux-x86_64", f"-O{level}", "-o", obj)
            run(args.cxx, "-O3", "-I", work, harness, obj, "-o", exe)
            programs[f"Jau O{level}"] = exe
        cpp = work / "cpp"
        run(args.cxx, "-O3", "-DJAU_REFERENCE", harness, "-o", cpp)
        programs["C++ O3"] = cpp
        timings = {name: [] for name in programs}
        checksum = None
        # Rotate which executable is measured first, and discard the warm-up.
        items = list(programs.items())
        for sample in range(args.samples + 1):
            order = items[sample % len(items):] + items[:sample % len(items)]
            for name, exe in order:
                output = subprocess.check_output([str(exe), str(args.iterations)], text=True)
                result, ms = output.split()
                if checksum is None:
                    checksum = result
                if result != checksum:
                    raise RuntimeError(f"checksum mismatch: {name}: {result} != {checksum}")
                if sample:
                    timings[name].append(float(ms))
        base = statistics.median(timings["Jau O0"])
        print(f"Iterations: {args.iterations:,}; samples: {args.samples}; checksum: {checksum}")
        for name, values in timings.items():
            ms = statistics.median(values)
            print(f"{name:8} {ms:9.3f} ms  {base / ms:.3f}x vs Jau O0")
if __name__ == "__main__":
    main()
