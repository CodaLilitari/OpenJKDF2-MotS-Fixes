#!/usr/bin/env bash
# Build a normal Linux or macOS game from this checkout and record local evidence.
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: bash $0 BUILD_DIRECTORY RECEIPT_DIRECTORY" >&2
    exit 2
fi
source_root=$(cd "$(dirname "$0")/.." && pwd -P)
build=$(python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$1")
receipts=$(python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$2")
for output in "$build" "$receipts"; do
    case "$output/" in "$source_root/"*) echo "Use output directories outside the checkout" >&2; exit 2;; esac
done
mkdir -p "$build" "$receipts"

export OPENJKDF2_RELEASE_COMMIT=$(git -C "$source_root" rev-parse HEAD)
export OPENJKDF2_RELEASE_COMMIT_SHORT=$(git -C "$source_root" rev-parse --short=8 HEAD)
export TARGET_BUILD_TESTS=0 DEBUG_QOL_CHEATS=0 EXPERIMENTAL_FIXED_POINT=0 OPENJKDF2_FORCE_ASAN=0
export OPENJKDF2_NO_ASAN=1
options=(-DCMAKE_BUILD_TYPE=Release -DOPENJKDF2_AGENT_HOOKS=OFF)
os=$(uname -s)
case "$os" in
    Linux) target=openjkdf2 ;;
    Darwin)
        target=openjkdf2-64
        export HOMEBREW_PREFIX=$(brew --prefix)
        options+=("-DCMAKE_OSX_ARCHITECTURES=$(uname -m)" "-DOPENJKDF2_MACOS_BUNDLE_DIR=$build")
        ;;
    *) echo "Use Linux or macOS for this native build check" >&2; exit 2 ;;
esac

{ cmake --version; "${CC:-cc}" --version; "${CXX:-c++}" --version; python3 --version; } > "$receipts/BUILD_TOOLS.txt"
cmake -S "$source_root" -B "$build" "${options[@]}"
cmake --build "$build" --target "$target" --parallel 2

if [[ "$os" == Linux ]]; then
    cd "$build"
    objects=(openjkdf2 libGameNetworkingSockets.so libdatachannel.so)
    for binary in "${objects[@]}"; do
        test -f "$binary"
        file "$binary" | grep -E 'ELF 64-bit.*x86-64'
        readelf -h -d "$binary"
        ldd -r "./$binary"
    done > "$receipts/BINARY_INSPECTION.txt"
    if grep -E 'not found|undefined symbol:' "$receipts/BINARY_INSPECTION.txt"; then exit 1; fi
    sha256sum "${objects[@]}" > "$receipts/SHA256SUMS.txt"
    sha256sum --check "$receipts/SHA256SUMS.txt"
else
    cd "$build"
    app=OpenJKDF2.app
    bin="$app/Contents/MacOS"
    plutil -lint "$app/Contents/Info.plist"
    test "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$app/Contents/Info.plist")" = "$target"
    test -x "$bin/$target" && test -s "$app/Contents/Resources/OpenJKDF2.icns"
    objects=("$bin/$target" "$bin"/*.dylib)
    for required in libGameNetworkingSockets.dylib libopenal.1.dylib libcrypto.dylib libz.1.dylib libdatachannel.dylib; do
        test -s "$bin/$required"
    done
    for binary in "${objects[@]}"; do
        lipo "$binary" -verify_arch "$(uname -m)"
        file "$binary"
        otool -L "$binary"
    done > "$receipts/BINARY_INSPECTION.txt"
    # install_name_tool updates the assembled bundle after the linker signs it.
    for library in "$bin"/*.dylib; do codesign --force --sign - "$library"; done
    codesign --force --sign - "$app"
    codesign --verify --strict --deep "$app"
    shasum -a 256 "${objects[@]}" > "$receipts/SHA256SUMS.txt"
    shasum -a 256 --check "$receipts/SHA256SUMS.txt"
fi
