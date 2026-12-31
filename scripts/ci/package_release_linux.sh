#!/usr/bin/env bash
# Package a Linux release build, made by scripts/check_desktop_source_build.sh,
# for a GitHub release: the game and the libraries it loads, how to play it,
# the licenses of what it carries, and the source it was built from. Writes
# PACKAGE_NAME.tar.gz and its .sha256 in OUTPUT_DIRECTORY.
set -euo pipefail

if [[ $# != 3 ]]; then
    echo "Usage: bash $0 BUILD_DIRECTORY OUTPUT_DIRECTORY PACKAGE_NAME" >&2
    exit 2
fi
if [[ "$(uname -s)" != Linux ]]; then
    echo "Package Linux builds with this script" >&2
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
copy_license lib/OpenDPlay/LICENSE OpenDPlay-LICENSE-Apache-2.0.txt
copy_license lib/OpenDPlay/LICENSE-ADDENDUM.md OpenDPlay-LICENSE-ADDENDUM.md
copy_license lib/OpenDPlay/NOTICE OpenDPlay-NOTICE.txt
copy_license resource/ssl/cacert.pem Mozilla-NSS-cacert-source.pem

cp "$source_root/docs/MODERN_GRAPHICS.md" "$stage/"
if [[ -n "${RELEASE_GRAPHICS_DIR:-}" ]]; then
    cp "$RELEASE_GRAPHICS_DIR/GRAPHICS_BUILD.txt" "$stage/"
    cp "$RELEASE_GRAPHICS_DIR/khronos/LICENSE.md" "$stage/licenses/Vulkan-Headers-LICENSE.md"
    cp -r "$RELEASE_GRAPHICS_DIR/khronos/LICENSES" "$stage/licenses/Vulkan-Headers"
fi
cp "$source_root/docs/BINARY_RELEASES.md" "$stage/HOW-TO-PLAY.md"
cp "$source_root/README.md" "$stage/README-OpenJKDF2.md"
cp "$source_root/CHANGELOG_FORK.md" "$source_root/THIRD_PARTY_NOTICES.md" "$stage/"
cp "$source_root/RETAIL_FIDELITY.md" "$stage/README-RETAIL-FIDELITY.md"
{
    printf 'Fork source: %s/%s/tree/%s\n' "${GITHUB_SERVER_URL:-https://github.com}" \
        "${GITHUB_REPOSITORY:-CodaLilitari/OpenJedaii}" "$commit"
    printf 'Upstream project: https://github.com/shinyquagsire23/OpenJKDF2\n'
    printf '\nExact engine, vendored, and submodule source checkout:\n'
    printf '  git clone --recurse-submodules %s/%s.git OpenJedaii\n' \
        "${GITHUB_SERVER_URL:-https://github.com}" "${GITHUB_REPOSITORY:-CodaLilitari/OpenJedaii}"
    printf '  git -C OpenJedaii checkout %s\n' "$commit"
    printf '  git -C OpenJedaii submodule update --init --recursive\n'
    printf 'Game data is not included; a licensed JK or MotS installation is required.\n'
} > "$stage/SOURCE_URL.txt"
git -C "$source_root" submodule status --recursive > "$stage/SUBMODULES.txt"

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
        # What the package carries itself, and the loader, which is glibc's.
        if [[ -e "$stage/$library" || "$library" == ld-linux* ]]; then continue; fi
        path=$(awk -v lib="$library" '$1 == lib && $3 ~ /^\// { print $3; exit }' "$stage/LINKAGE.txt")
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
printf '%s\n' "$out/$archive"
