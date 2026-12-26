#!/bin/sh
# Install what all three images need on Linux x86-64: the Telink SDK and the
# TC32 compiler at the versions in tools/toolchain.env, then the Arm compiler
# and the libraries of the main MCU's firmware. They go to work/toolchain, or
# to F5_TOOLS if set. Whatever is already there is kept, so the script can be
# run again.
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

echo
if [ "$tools" != work/toolchain ]; then
    echo "Add this line to local.mk so that make finds the tools:"
    echo "F5_TOOLS := $tools"
fi
echo "Next: make venv, make doctor, then make -j4"
