#!/bin/sh
# Install what every image needs on Linux x86-64: the Telink SDK and the
# TC32 compiler at the versions in tools/toolchain.env, then the Arm compiler
# and the libraries of the main MCU's firmware, then JieLi's compiler and the
# libraries of the SI companion. They go to work/toolchain, or to F5_TOOLS if
# set. Whatever is already there is kept, so the script can be run again.
set -eu
cd "$(dirname "$0")/.."
. tools/toolchain.env

if [ "$(uname -s)-$(uname -m)" != Linux-x86_64 ]; then
    echo "Telink ships this compiler for Linux x86-64 and Windows only." >&2
    echo "On Windows run tools/setup.ps1." >&2
    exit 1
fi

tools=${F5_TOOLS:-work/toolchain}
sdk=$tools/sdk/$F5_SDK_VERSION
mkdir -p "$tools"
tmp=$(mktemp -d "$tools/download.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

check() {
    echo "$2  $1" | sha256sum -c --quiet -
}

if [ -d "$sdk" ]; then
    echo "SDK $F5_SDK_VERSION: already in $sdk"
else
    echo "SDK $F5_SDK_VERSION: downloading"
    curl -fL --retry 3 "https://codeload.github.com/telink-semi/tc_platform_sdk/tar.gz/$F5_SDK_REV" \
        -o "$tmp/sdk.tar.gz"
    mkdir "$tmp/sdk"
    tar -xzf "$tmp/sdk.tar.gz" -C "$tmp/sdk" --strip-components=1
    check "$tmp/sdk/chip/B80/drivers/lib/libdriver_b80.a" "$F5_SDK_LIB_SHA256"
    # The controller and the receiver carry the flash package of the B80.
    sed -i '/^#define PACKAGE_TYPE/s/OTP_PACKAGE/FLASH_PACKAGE/' \
        "$tmp/sdk/demo/vendor/common/B80/calibration/calibration.h"
    mkdir -p "$tools/sdk"
    mv "$tmp/sdk" "$sdk"
fi

if [ -x "$tools/tc32/bin/tc32-elf-gcc" ]; then
    echo "TC32 compiler: already in $tools/tc32"
else
    echo "TC32 compiler: downloading"
    curl -fL --retry 3 "$F5_TC32_LINUX_URL" -o "$tmp/tc32.tar.xz"
    check "$tmp/tc32.tar.xz" "$F5_TC32_LINUX_SHA256"
    mkdir "$tmp/tc32"
    tar -xJf "$tmp/tc32.tar.xz" -C "$tmp/tc32"
    rm -rf "$tools/tc32"
    mv "$tmp/tc32/tc32" "$tools/tc32"
fi

# The main MCU's parts, each a tarball with one directory in it.
fetch() {
    dir=$tools/$1
    if [ -d "$dir" ]; then
        echo "$1: already in $dir"
        return
    fi
    echo "$1: downloading"
    curl -fL --retry 3 "$2" -o "$tmp/$1.tar.gz"
    check "$tmp/$1.tar.gz" "$3"
    mkdir "$tmp/$1"
    tar -xzf "$tmp/$1.tar.gz" -C "$tmp/$1" --strip-components=1
    mv "$tmp/$1" "$dir"
}

fetch gcc12 "$F5_GCC12_LINUX_URL" "$F5_GCC12_LINUX_SHA256"
fetch EasyFlash "$F5_EASYFLASH_URL" "$F5_EASYFLASH_SHA256"
fetch STM32F10x "$F5_STM32F10X_URL" "$F5_STM32F10X_SHA256"

# The SI companion's compiler. The archive has other JieLi cores in it too.
jieli=jieli-linux-toolchains-$F5_JIELI_VERSION
if [ -d "$tools/$jieli" ]; then
    echo "JieLi compiler: already in $tools/$jieli"
else
    echo "JieLi compiler: downloading"
    curl -fL --retry 3 "$F5_JIELI_URL" -o "$tmp/jieli.tar.xz"
    check "$tmp/jieli.tar.xz" "$F5_JIELI_SHA256"
    tar -xJf "$tmp/jieli.tar.xz" -C "$tmp" "$jieli/common" "$jieli/pi32v2"
    mv "$tmp/$jieli" "$tools/$jieli"
fi

# Fetch only the original C sources, headers, ROM map and four BR23 archives.
# Publish a verified tree as a unit. Never patch an installed SDK in place.
. tools/soundbox.sh
soundbox=$tools/$F5_SOUNDBOX_DIR
if [ -e "$soundbox" ] || [ -L "$soundbox" ]; then
    if ! verify_soundbox "$tools"; then
        echo "Soundbox SDK changed. Move $soundbox aside and rerun tools/setup.sh." >&2
        exit 1
    fi
    echo "Soundbox SDK: already in $soundbox"
else
    echo "Soundbox SDK: downloading"
    (
        git init -q "$tmp/soundbox"
        cd "$tmp/soundbox"
        git remote add origin "$F5_SOUNDBOX_URL"
        git fetch -q --depth=1 --no-tags --filter=blob:none origin "$F5_SOUNDBOX_REV"
        git sparse-checkout set --no-cone "/$F5_SOUNDBOX_DIR/**/*.[ch]" \
            "/$F5_SOUNDBOX_DIR/cpu/br23/maskrom_stubs.ld" \
            "/$F5_BR23_DIR/btctrler.a" "/$F5_BR23_DIR/$F5_BR23_TOOLBOX" \
            "/$F5_BR23_DIR/cpu.a" "/$F5_BR23_DIR/system.a"
        git -c core.autocrlf=false checkout -q --detach "$F5_SOUNDBOX_REV"
        verify_soundbox . || { echo "Soundbox SDK checksum failed." >&2; exit 1; }
    )
    mkdir -p "${soundbox%/*}"
    mv -T "$tmp/soundbox/$F5_SOUNDBOX_DIR" "$soundbox"
fi

# The three micro-ecc files.
fetch_file() {
    # The name has no version, so an older file is told by its hash.
    if [ -f "$tools/$1" ] && check "$tools/$1" "$3" 2>/dev/null; then
        echo "$1: already in $tools"
        return
    fi
    echo "$1: downloading"
    curl -fL --retry 3 "$2/${1##*/}" -o "$tmp/file"
    check "$tmp/file" "$3"
    mkdir -p "$tools/${1%/*}"
    mv "$tmp/file" "$tools/$1"
}

fetch_file micro-ecc/uECC.c "$F5_UECC_URL" "$F5_UECC_C_SHA256"
fetch_file micro-ecc/uECC.h "$F5_UECC_URL" "$F5_UECC_H_SHA256"
fetch_file micro-ecc/LICENSE.txt "$F5_UECC_URL" "$F5_UECC_LICENSE_SHA256"

echo
if [ "$tools" != work/toolchain ]; then
    echo "Add this line to local.mk so that make finds the tools:"
    echo "F5_TOOLS := $tools"
fi
echo "Next: make venv, make doctor, then make -j4"
