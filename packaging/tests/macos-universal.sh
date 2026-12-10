#!/bin/sh
# Exercise the distribution combiner with real Mach-O inputs on macOS.
set -eu
combine=$(cd "$(dirname "$0")/../.." && pwd)/combine_macos_appbundles.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
printf 'int main(void) { return 0; }\n' > main.c
printf 'int library(void) { return 0; }\n' > library.c
for arch in arm64 x86_64; do
    case $arch in
        arm64) bundle=OpenJKDF2.app ;;
        x86_64) bundle=OpenJKDF2_x86_64.app ;;
    esac
    bin=$bundle/Contents/MacOS
    mkdir -p "$bin"
    cat > "$bundle/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>openjkdf2-64</string>
<key>CFBundleIdentifier</key><string>org.openjkdf2.packaging-test</string>
<key>CFBundlePackageType</key><string>APPL</string>
</dict></plist>
EOF
    xcrun clang -g -arch "$arch" main.c -o "$bin/openjkdf2-64"
    xcrun dsymutil "$bin/openjkdf2-64" -o "$bin/openjkdf2-64.dsym"
    for name in libGameNetworkingSockets.dylib libcrypto.dylib libopenal.1.dylib libz.1.dylib; do
        xcrun clang -arch "$arch" -dynamiclib library.c -o "$bin/$name"
    done
done
# A dependency can already be universal in either input (e.g. OpenSSL).
intel=OpenJKDF2_x86_64.app/Contents/MacOS
arm=OpenJKDF2.app/Contents/MacOS
lipo -create "$arm/libcrypto.dylib" "$intel/libcrypto.dylib" -output both.dylib
cp both.dylib "$intel/libcrypto.dylib"
sh "$combine"
out=OpenJKDF2_universal.app/Contents/MacOS
for file in "$out/openjkdf2-64" "$out"/*.dylib; do
    lipo "$file" -verify_arch arm64 x86_64
done
# The desktop fork's JK Zone feature optionally loads libdatachannel.
# A build without it is valid. If it is bundled it needs both slices.
test ! -e "$out/libdatachannel.dylib"
for bin in "$arm" "$intel"; do
    cp "$bin/libopenal.1.dylib" "$bin/libdatachannel.dylib"
done
licenses=OpenJKDF2.app/Contents/Resources/licenses
mkdir -p "$licenses"
printf '%s\n' 'JK Zone notices fixture' > "$licenses/THIRD_PARTY_NOTICES.md"
sh "$combine"
lipo "$out/libdatachannel.dylib" -verify_arch arm64 x86_64
codesign --verify --deep --strict OpenJKDF2_universal.app
cmp "$licenses/THIRD_PARTY_NOTICES.md" OpenJKDF2_universal.app/Contents/Resources/licenses/THIRD_PARTY_NOTICES.md
mv "$arm/libdatachannel.dylib" rtc-arm.dylib
if sh "$combine"; then
    echo 'Combined bundle despite missing arm64 JK Zone library' >&2
    exit 1
fi
mv rtc-arm.dylib "$arm/libdatachannel.dylib"
rm "$intel/libdatachannel.dylib"
if sh "$combine"; then
    echo 'Combined bundle despite missing Intel JK Zone library' >&2
    exit 1
fi
rm "$arm/libdatachannel.dylib"
rm "$intel/libopenal.1.dylib"
if sh "$combine"; then
    echo 'Combined bundle despite missing Intel OpenAL' >&2
    exit 1
fi
