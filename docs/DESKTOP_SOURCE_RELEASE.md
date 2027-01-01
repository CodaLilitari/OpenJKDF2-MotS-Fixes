# Build a desktop source release

For an Indy-enabled build, use [the Indy instructions](INDY.md) alongside
the desktop prerequisites below. The extra gameplay target is opt-in and
requires its own pinned source tree. Older tags predate this option.

Use the tag and full commit from the fork’s release page. These commands build the regular game with its desktop renderer, audio, and multiplayer support. Keep each build directory beside the checkout. Supply your own installed, licensed Jedi Knight or Mysteries of the Sith data when playing.

```sh
git clone https://github.com/CodaLilitari/OpenJedaii.git
cd OpenJedaii
release_tag='replace-with-the-release-tag'
git switch --detach "$release_tag"
git rev-parse HEAD
git submodule sync --recursive
git submodule update --init --recursive
git submodule status --recursive
```

Compare `HEAD` with the release’s full commit. Every submodule line should start with a space. GitHub’s generated source ZIP and tarball omit submodule contents. Building requires network access for dependencies. Use one working checkout per simultaneous build since some dependency build steps patch their local sources.

## Linux x86-64

On Ubuntu 24.04, install the development tools and libraries below.

```sh
sudo apt-get update
sudo apt-get install -y build-essential clang cmake make git python3-venv bison imagemagick zsh \
  libgtk-3-dev libopenal-dev libglew-dev libssl-dev libprotobuf-dev libpng-dev \
  libcurl4-openssl-dev protobuf-compiler libx11-dev libxext-dev libxcursor-dev \
  libxinerama-dev libxi-dev libxrandr-dev libxss-dev libxxf86vm-dev libxtst-dev \
  libxfixes-dev libxkbcommon-dev libwayland-dev wayland-protocols libasound2-dev \
  libpulse-dev libdbus-1-dev libudev-dev
python3 -m venv ../openjkdf2-build-python
. ../openjkdf2-build-python/bin/activate
python -m pip install cogapp==3.6.0 Pillow==12.3.0
CC=clang CXX=clang++ bash scripts/check_desktop_source_build.sh ../openjkdf2-linux ../linux-receipts
```

The script checks the game and its GameNetworkingSockets library with `readelf` and `ldd -r`. Run the executable from its build tree so the development libraries remain available.

```sh
OPENJKMOTS_ROOT="/path/to/installed/Mysteries of the Sith" ../openjkdf2-linux/openjkdf2 -motsCompat
```

For Jedi Knight, set `OPENJKDF2_ROOT` to that game's data and omit `-motsCompat`.

## macOS on Apple Silicon or Intel

Install Xcode Command Line Tools (`xcode-select --install` if needed) and Homebrew for your Mac’s native architecture. Open a native terminal. The checks build an arm64 app on Apple Silicon and an x86_64 app on Intel.

```sh
brew install cmake imagemagick openal-soft glew libmodplug libpng openssl@3
python3 -m venv ../openjkdf2-build-python
. ../openjkdf2-build-python/bin/activate
python -m pip install cogapp==3.6.0 Pillow==12.3.0 generate-iconset==1.2.0
CC=clang CXX=clang++ bash scripts/check_desktop_source_build.sh ../openjkdf2-macos ../macos-receipts
OPENJKMOTS_ROOT="/path/to/installed/Mysteries of the Sith" \
  ../openjkdf2-macos/OpenJKDF2.app/Contents/MacOS/openjkdf2-64 -motsCompat
```

The script checks the app’s metadata, inspects the Mach-O architecture and linkage of the game and each bundled library, and applies and verifies a local ad-hoc signature. The companion dSYM remains in the build directory for debugging. Hashes describe the build on your Mac. Keep the Homebrew runtime dependencies installed. Use `OPENJKDF2_ROOT` and omit `-motsCompat` for Jedi Knight.

## Windows x64 from Ubuntu 24.04 or WSL2

Use Ubuntu or WSL2 Ubuntu for the MinGW cross-build. A WSL checkout and build directory on the Linux filesystem avoid Windows filesystem permission and case differences. These Bash commands use the same full-game CMake target as the Windows x64 retail-fidelity check.

```sh
sudo apt-get update
sudo apt-get install -y build-essential clang cmake file git make mingw-w64 \
  libegl-dev libgl-dev libgl1-mesa-dri python3-venv zip zsh
sudo update-alternatives --set x86_64-w64-mingw32-gcc /usr/bin/x86_64-w64-mingw32-gcc-posix
sudo update-alternatives --set x86_64-w64-mingw32-g++ /usr/bin/x86_64-w64-mingw32-g++-posix
python3 -m venv ../openjkdf2-build-python
. ../openjkdf2-build-python/bin/activate
python -m pip install cogapp==3.6.0 Pillow==12.3.0
src=$(pwd -P)
out=$(cd .. && pwd -P)/build_win64
records=$(cd .. && pwd -P)/openjkdf2-windows-receipts
stage=$(cd .. && pwd -P)/openjkdf2-windows-x64
python3 -B scripts/ci/windows_x64_verification.py before --source "$src" --records "$records"
cmake -S "$src" -B "$out" --toolchain "$src/cmake_modules/toolchain_mingw.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DOPENJKDF2_AGENT_HOOKS=OFF
cmake --build "$out" --target PROTOBUF --parallel 2
cmake --build "$out" --target PROTOC --parallel 2
cmake --build "$out" --target openjkdf2-64 --parallel 2
python3 -B scripts/ci/windows_x64_verification.py after --source "$src" --records "$records"
python3 -B scripts/ci/windows_x64_verification.py verify \
  --source "$src" --records "$records" --build "$out" --stage "$stage"
```

Use a fresh staging directory for each build. The verifier collects the executable and required DLLs, checks the x64 PE headers and transitive dependencies, and writes a hash manifest and dependency notices to the receipts directory. Copy the staging directory to Windows and start PowerShell inside it.

```powershell
$env:OPENJKMOTS_ROOT = 'C:\Games\Mysteries of the Sith'
.\openjkdf2-64.exe -motsCompat
```

Use `$env:OPENJKDF2_ROOT` and `.\openjkdf2-64.exe` for Jedi Knight.

## Build evidence and distribution

The **Desktop source release build checks** workflow verifies Windows x64 with the fork's existing PE architecture and DLL import audits. Separate jobs build Ubuntu x64, macOS Intel, and macOS Apple Silicon and inspect the resulting binaries on their native hosts. The workflow retains source identities, host/build information, checksums and other text/JSON receipts. A successful build does not exercise retail gameplay. Each release also carries ready-to-run builds for Windows x64 and Linux x86-64, made by the release workflow ([Playing a release build](BINARY_RELEASES.md)); the [fork’s distribution and provenance notes](../RETAIL_FIDELITY.md#distribution-and-provenance-boundary) cover them. On macOS, build the release as above.
