#!/usr/bin/env python3
"""Compile the real pinned predicate in a tiny host-only fixture; never opens a GPU."""
import argparse
import hashlib
import pathlib
import subprocess
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--mesa", type=pathlib.Path, default=HERE.parent.parent / "img-pvr-working")
    args = p.parse_args()
    repo = args.mesa.resolve()
    path = repo / "src/imagination/vulkan/pvr_arch_cmd_buffer.c"
    data = path.read_text()
    prefix = "static bool\npvr_sub_cmd_gfx_skips_empty_tiles("
    start = data.index(prefix)
    end = data.index("\n}\n", start) + 3
    predicate = data[start:end]
    print("Input commit:", subprocess.check_output(["git", "-C", str(repo), "rev-parse", "HEAD"], text=True).strip(), flush=True)
    print("Predicate SHA256:", hashlib.sha256(predicate.encode()).hexdigest(), flush=True)
    with tempfile.TemporaryDirectory(prefix="tile-predicate-") as d:
        d = pathlib.Path(d)
        (d / "predicate.inc").write_text(predicate)
        exe = d / "predicate"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=undefined", "-fno-sanitize-recover=all",
                        "-I", str(d), str(HERE / "predicate_harness.c"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
if __name__ == "__main__":
    main()
