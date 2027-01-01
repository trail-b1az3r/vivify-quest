#!/usr/bin/env python3
"""Builds and runs the Geometry CPU Patch V4 host tests (expansion_test.cpp)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def main():
    tool = os.path.join(tempfile.mkdtemp(prefix="vivify-expansion-"), "expansion_test")
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-I", os.path.join(ROOT, "include"), "-o", tool,
                    os.path.join(HERE, "expansion_test.cpp"),
                    os.path.join(ROOT, "src", "VivifyGeometryExpansion.cpp"),
                    os.path.join(ROOT, "src", "VivifyGeometryRouting.cpp")], check=True)
    return subprocess.run([tool]).returncode


if __name__ == "__main__":
    sys.exit(main())
