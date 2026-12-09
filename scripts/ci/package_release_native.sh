#!/usr/bin/env bash
# Package a Linux or macOS release build, made by
# scripts/check_desktop_source_build.sh, for a GitHub release: the game and
# the libraries it loads, how to play it, the licenses of what it carries,
# and the source it was built from. Writes PACKAGE_NAME.tar.gz (Linux) or
# PACKAGE_NAME.zip (macOS) and its .sha256 in OUTPUT_DIRECTORY.
set -euo pipefail

if [[ $# != 3 ]]; then
    echo "Usage: bash $0 BUILD_DIRECTORY OUTPUT_DIRECTORY PACKAGE_NAME" >&2
    exit 2
fi
source_root=$(cd "$(dirname "$0")/../.." && pwd -P)
build=$(cd "$1" && pwd -P)
mkdir -p "$2"
out=$(cd "$2" && pwd -P)
name=$3
if [[ ! "$name" =~ ^[A-Za-z0-9._-]+$ ]]; then
    echo "Package names are letters, digits, dots, dashes and underscores" >&2
    exit 2
fi
stage="$out/$name"
if [[ -e "$stage" ]]; then
    echo "$stage already exists" >&2
    exit 2
fi
mkdir -p "$stage/licenses"
commit=$(git -C "$source_root" rev-parse HEAD)

copy_license() {
    test -f "$source_root/$1"
    cp "$source_root/$1" "$stage/licenses/$2"
}
copy_license LICENSE.md OpenJKDF2-LICENSE.md
copy_license 3rdparty/json/LICENSE.MIT nlohmann-json-LICENSE.MIT
copy_license src/external/libsmacker/COPYING libsmacker-COPYING-LGPL-2.1.txt
copy_license src/external/libsmusher/LICENSE libsmusher-LICENSE.txt
copy_license src/external/fcaseopen/LICENSE.txt fcaseopen-LICENSE.txt
copy_license src/external/nativefiledialog-extended/LICENSE nativefiledialog-extended-LICENSE.txt
copy_license lib/SDL/LICENSE.txt SDL-LICENSE.txt
copy_license lib/SDL/src/hidapi/LICENSE.txt SDL-hidapi-LICENSE-selector.txt
copy_license lib/SDL/src/hidapi/LICENSE-bsd.txt SDL-hidapi-LICENSE-BSD.txt
copy_license lib/SDL/src/video/yuv2rgb/LICENSE SDL-yuv2rgb-LICENSE.txt
copy_license lib/SDL_mixer/LICENSE.txt SDL_mixer-LICENSE.txt
copy_license lib/SDL_mixer/src/dr_libs/LICENSE dr_libs-LICENSE.txt
copy_license lib/SDL_mixer/external/ogg/COPYING ogg-COPYING.txt
copy_license lib/SDL_mixer/external/vorbis/COPYING vorbis-COPYING.txt
copy_license lib/SDL_mixer/external/opus/COPYING opus-COPYING.txt
copy_license lib/SDL_mixer/external/opus/LICENSE_PLEASE_READ.txt opus-LICENSE_PLEASE_READ.txt
copy_license lib/SDL_mixer/external/opusfile/COPYING opusfile-COPYING.txt
copy_license lib/freeglut/COPYING freeglut-COPYING.txt
copy_license lib/glew/LICENSE.txt GLEW-LICENSE.txt
copy_license lib/libpng/LICENSE libpng-LICENSE.txt
copy_license lib/zlib/LICENSE zlib-LICENSE.txt
copy_license lib/physfs/LICENSE.txt PhysicsFS-LICENSE.txt
copy_license lib/openal/COPYING OpenAL-Soft-COPYING-LGPL-2.0.txt
copy_license lib/openal/BSD-3Clause OpenAL-Soft-BSD-3-Clause.txt
copy_license lib/GameNetworkingSockets/LICENSE GameNetworkingSockets-LICENSE.txt
copy_license lib/GameNetworkingSockets/src/external/picojson/LICENSE picojson-LICENSE.txt
copy_license lib/GameNetworkingSockets/src/external/abseil/LICENSE Abseil-LICENSE.txt
copy_license lib/GameNetworkingSockets/src/external/webrtc/LICENSE WebRTC-LICENSE.txt
copy_license lib/protobuf/LICENSE protobuf-LICENSE.txt
copy_license lib/libdatachannel/LICENSE libdatachannel-LICENSE-MPL-2.0.txt
copy_license lib/libdatachannel/deps/libjuice/LICENSE libjuice-LICENSE-MPL-2.0.txt
copy_license lib/libdatachannel/deps/usrsctp/LICENSE.md usrsctp-LICENSE-BSD-3-Clause.md
copy_license lib/libdatachannel/deps/plog/LICENSE plog-LICENSE-MIT.txt
copy_license lib/mbedtls/LICENSE Mbed-TLS-LICENSE.txt
copy_license resource/ssl/cacert.pem Mozilla-NSS-cacert-source.pem

cp "$source_root/docs/BINARY_RELEASES.md" "$stage/HOW-TO-PLAY.md"
cp "$source_root/README.md" "$stage/README-OpenJKDF2.md"
cp "$source_root/CHANGELOG_FORK.md" "$source_root/THIRD_PARTY_NOTICES.md" "$stage/"
cp "$source_root/RETAIL_FIDELITY.md" "$stage/README-RETAIL-FIDELITY.md"
{
    printf 'Fork source: %s/%s/tree/%s\n' "${GITHUB_SERVER_URL:-https://github.com}" \
        "${GITHUB_REPOSITORY:-CodaLilitari/OpenJKDF2-MotS-Fixes}" "$commit"
    printf 'Upstream project: https://github.com/shinyquagsire23/OpenJKDF2\n'
    printf '\nExact engine, vendored, and submodule source checkout:\n'
    printf '  git clone --recurse-submodules %s/%s.git OpenJKDF2-MotS-Fixes\n' \
        "${GITHUB_SERVER_URL:-https://github.com}" "${GITHUB_REPOSITORY:-CodaLilitari/OpenJKDF2-MotS-Fixes}"
    printf '  git -C OpenJKDF2-MotS-Fixes checkout %s\n' "$commit"
    printf '  git -C OpenJKDF2-MotS-Fixes submodule update --init --recursive\n'
    printf 'Game data is not included; a licensed JK or MotS installation is required.\n'
} > "$stage/SOURCE_URL.txt"
git -C "$source_root" submodule status --recursive > "$stage/SUBMODULES.txt"

case "$(uname -s)" in
    Linux)
        for file in openjkdf2 libGameNetworkingSockets.so libdatachannel.so; do
            cp "$build/$file" "$stage/"
        done
        # The game opens libGameNetworkingSockets.so by name, and the build
        # left its own directories as the places to look: look beside the
        # game instead. ($ORIGIN is for the loader, not the shell.)
        # shellcheck disable=SC2016
        patchelf --set-rpath '$ORIGIN' "$stage/openjkdf2"
        # shellcheck disable=SC2016
        readelf -d "$stage/openjkdf2" | grep -E 'R(UN)?PATH' | grep -qF '[$ORIGIN]'
        (
            cd "$stage"
            for binary in openjkdf2 libGameNetworkingSockets.so libdatachannel.so; do
                file "$binary" | grep -E 'ELF 64-bit.*x86-64'
                ldd -r "./$binary"
            done
        ) > "$stage/LINKAGE.txt"
        if grep -E 'not found|undefined symbol:' "$stage/LINKAGE.txt"; then exit 1; fi
        {
            printf 'Libraries the game, libGameNetworkingSockets.so and libdatachannel.so load\n'
            printf 'from the system, with the Ubuntu package each came from on the build machine:\n\n'
            for binary in openjkdf2 libGameNetworkingSockets.so libdatachannel.so; do
                readelf -d "$stage/$binary" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'
            done | sort -u | while read -r library; do
                path=$(cd "$stage" && ldd ./openjkdf2 ./libGameNetworkingSockets.so ./libdatachannel.so \
                    | awk -v lib="$library" '$1 == lib && $3 ~ /^\// { print $3; exit }')
                package='?'
                if [[ -n "$path" ]]; then
                    real=$(readlink -f "$path")
                    package=$(dpkg -S "$real" 2>/dev/null || dpkg -S "${real/#\/usr\/lib/\/lib}" 2>/dev/null || true)
                    package=${package%%:*}
                fi
                printf '%-28s %s\n' "$library" "${package:-?}"
            done
            printf '\nThe newest glibc symbol version they need: '
            objdump -T "$stage/openjkdf2" "$stage/libGameNetworkingSockets.so" "$stage/libdatachannel.so" \
                | grep -o 'GLIBC_[0-9][0-9.]*' | sort -uV | tail -1
            # shellcheck disable=SC1091
            printf 'Build machine: %s\n' "$(. /etc/os-release && printf '%s' "$PRETTY_NAME")"
        } > "$stage/DEPENDENCIES.txt"
        (cd "$stage" && find . -type f ! -name SHA256SUMS.txt -printf '%P\0' | sort -z | xargs -0 sha256sum) > "$stage/SHA256SUMS.txt"
        (cd "$stage" && sha256sum --check --quiet SHA256SUMS.txt)
        archive="$name.tar.gz"
        tar -C "$out" -czf "$out/$archive" "$name"
        (cd "$out" && sha256sum "$archive" > "$archive.sha256")
        ;;
    Darwin)
        cp -R "$build/OpenJKDF2.app" "$stage/"
        # Everything the app loads is in the app or in macOS itself.
        python3 - "$stage/OpenJKDF2.app/Contents/MacOS" <<'PY'
import os, subprocess, sys
macos = sys.argv[1]
bad = []
for name in sorted(os.listdir(macos)):
    path = os.path.join(macos, name)
    if not os.path.isfile(path):
        continue
    kind = subprocess.run(["file", "-b", path], capture_output=True, text=True).stdout
    if "Mach-O" not in kind:
        continue
    own = subprocess.run(["otool", "-D", path], capture_output=True, text=True).stdout.splitlines()[1:]
    rpaths, lines = [], subprocess.run(["otool", "-l", path], capture_output=True, text=True, check=True).stdout.splitlines()
    for i, line in enumerate(lines):
        if line.strip() == "cmd LC_RPATH":
            rpaths.append(lines[i + 2].split()[1])
    for line in subprocess.run(["otool", "-L", path], capture_output=True, text=True, check=True).stdout.splitlines()[1:]:
        dep = line.strip().split(" (")[0]
        if dep in own or dep.startswith(("/usr/lib/", "/System/Library/", "@executable_path/", "@loader_path/")):
            continue
        if dep.startswith("@rpath/"):
            leaf = dep[len("@rpath/"):]
            found = [r for r in rpaths if r.startswith(("@executable_path", "@loader_path"))
                     and os.path.exists(os.path.normpath(os.path.join(macos, r.split("/", 1)[1] if "/" in r else "", leaf)))]
            if found:
                continue
        bad.append(f"{name}: {dep}")
if bad:
    print("The app loads libraries from outside the app and macOS:", *bad, sep="\n  ", file=sys.stderr)
    sys.exit(1)
print("The app loads only its own libraries and macOS's.")
PY
        codesign --verify --strict --deep "$stage/OpenJKDF2.app"
        (cd "$stage" && find . -type f ! -name SHA256SUMS.txt -print0 | sort -z | xargs -0 shasum -a 256) > "$stage/SHA256SUMS.txt"
        (cd "$stage" && shasum -a 256 --check --quiet SHA256SUMS.txt)
        archive="$name.zip"
        ditto -c -k --keepParent "$stage" "$out/$archive"
        (cd "$out" && shasum -a 256 "$archive" > "$archive.sha256")
        ;;
    *)
        echo "Package Linux or macOS builds with this script" >&2
        exit 2
        ;;
esac
printf '%s\n' "$out/$archive"
