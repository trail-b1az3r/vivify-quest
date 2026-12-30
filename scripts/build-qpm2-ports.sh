#!/usr/bin/env bash
# Build CustomJSONData, Tracks, Noodle Extensions and Chroma for a game whose
# modding libraries are only on qpm 2 (Beat Saber 1.47.0), from the ports'
# 1.45.3 sources, and install the first two where Vivify's `qpm2 restore`
# finds them.
#
#   scripts/build-qpm2-ports.sh <target> <ports checkout> <headers folder>
#
# e.g. scripts/build-qpm2-ports.sh 1.47.0 ports headers
#
# <target> is a file in targets/; its patches are in targets/<target>-patches,
# after those for every target in targets/ports-patches.
# The headers folder holds a checkout of each of the target's headerSources.
# Needs qpm2, cmake, ninja, curl, and rustup's nightly with the
# aarch64-linux-android target.
set -euo pipefail

if [ $# -ne 3 ]; then
  sed -n '2,/^set /p' "$0" | sed '$d;s/^# \{0,1\}//'
  exit 2
fi
target=$1
ports=$(realpath "$2")
headers=$(realpath "$3")
root=$(cd "$(dirname "$0")/.." && pwd)

cd "$ports"
for patch in "$root/targets/ports-patches"/*.patch "$root/targets/$target-patches"/*.patch; do
  git apply --verbose "$patch"
done
# The ports repository's Chroma is bsq-ports/Chroma's v1.45.3 branch without
# its CMakeLists.txt; take that file from the same commit (see build.yml).
if [ ! -f Chroma/CMakeLists.txt ]; then
  curl -fsSL -o Chroma/CMakeLists.txt \
    https://raw.githubusercontent.com/bsq-ports/Chroma/4a0af13fc24c2d827333f1041097593c020e2033/CMakeLists.txt
fi

for port in CustomJSONData Tracks NoodleExtensions Chroma; do
  echo "== $port for Beat Saber $target"
  cd "$ports/$port"
  python3 "$root/scripts/qpm2-workspace.py" migrate . --target "$target"
  qpm2 ndk resolve -d
  qpm2 restore
  python3 "$root/scripts/qpm2-workspace.py" cmake . --target "$target" --headers "$headers"

  if [ "$port" = Tracks ]; then
    bin="$(cat ndkpath.txt)/toolchains/llvm/prebuilt/linux-x86_64/bin"
    (
      cd tracks_rs_link
      export CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$bin/aarch64-linux-android24-clang"
      export CC_aarch64_linux_android="$bin/aarch64-linux-android24-clang"
      export CXX_aarch64_linux_android="$bin/aarch64-linux-android24-clang++"
      export AR_aarch64_linux_android="$bin/llvm-ar"
      cargo +nightly build --release --locked --target aarch64-linux-android
    )
  fi

  rm -rf build ./*.qpkg ./*.qmod
  cmake -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -B build .
  cmake --build build
  qpm2 qpkg --no-build
  qpm2 install --path ./*.qpkg
  qpm2 qmod zip --skip_build
  python3 "$root/scripts/port-qmods.py" --target "$target" pack .
done

# Each mod's library in one QMOD only: a second copy crashes Noodle maps.
cd "$ports"
python3 "$root/scripts/port-qmods.py" --target "$target" check CustomJSONData Tracks NoodleExtensions Chroma
