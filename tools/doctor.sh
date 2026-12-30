#!/bin/sh
# Report what the build and the tests need and whether it is in place.
# Run it as "make doctor", which passes the paths the build would use.
. tools/toolchain.env
failed=0

ok() { printf '  ok       %s\n' "$1"; }
missing() { printf '  MISSING  %s\n           %s\n' "$1" "$2"; failed=1; }
optional() { printf '  absent   %s\n           %s\n' "$1" "$2"; }

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -c1-64
    else
        shasum -a 256 "$1" | cut -c1-64
    fi
}

setup='Run tools/setup.sh, or tools/setup.ps1 on Windows.'
lib=$F5_SDK/chip/B80/drivers/lib/libdriver_b80.a
calibration=$F5_SDK/demo/vendor/common/B80/calibration/calibration.h

echo "To build:"
if [ ! -f "$lib" ]; then
    missing "Telink SDK $F5_SDK_VERSION in $F5_SDK" "$setup Or set F5_SDK to an existing copy."
elif [ "$(sha256 "$lib")" != "$F5_SDK_LIB_SHA256" ]; then
    missing "Telink SDK $F5_SDK_VERSION in $F5_SDK" "It holds a different SDK version: libdriver_b80.a does not match."
elif ! grep -q '^#define PACKAGE_TYPE[[:space:]]*FLASH_PACKAGE' "$calibration"; then
    missing "SDK built for the flash package" "Set PACKAGE_TYPE to FLASH_PACKAGE in $calibration"
else
    ok "Telink SDK $F5_SDK_VERSION in $F5_SDK"
fi

if version=$("${CROSS}gcc" -dumpversion 2>/dev/null); then
    ok "tc32-elf-gcc $version in $F5_BIN"
else
    missing "tc32-elf-gcc in $F5_BIN" "$setup Or set F5_BIN to the directory that holds it."
fi

if "$HOSTCC" --version >/dev/null 2>&1; then
    ok "host C compiler: $HOSTCC"
else
    missing "host C compiler: $HOSTCC" "Install one, or pass HOSTCC=. It builds telink/tools/image-crc.c."
fi

# main/Makefile looks in the same two places.
echo "To build the main MCU's firmware:"
for part in gcc12/bin/arm-none-eabi-gcc EasyFlash/easyflash STM32F10x/Libraries; do
    if [ -e "$F5_TOOLS/$part" ]; then
        ok "${part%%/*} in $F5_TOOLS"
    elif [ -e "../$part" ]; then
        ok "${part%%/*} next to the checkout"
    else
        optional "${part%%/*} in $F5_TOOLS" "$setup"
    fi
done

# JieLi ships this compiler for Linux only, so Windows leaves the image out.
if [ "${OS:-}" != Windows_NT ]; then
    echo "To build the SI companion's firmware:"
    clang=$F5_TOOLS/jieli-linux-toolchains-$F5_JIELI_VERSION/pi32v2/bin/clang
    if [ ! -f "$clang" ]; then
        optional "JieLi compiler $F5_JIELI_VERSION in $F5_TOOLS" "$setup"
    elif [ "$(sha256 "$clang")" != "$F5_JIELI_CLANG_SHA256" ]; then
        missing "JieLi compiler $F5_JIELI_VERSION in $F5_TOOLS" "Its clang does not match. Remove the directory, then: $setup"
    else
        ok "JieLi compiler $F5_JIELI_VERSION in $F5_TOOLS"
    fi
    library() {
        if [ ! -f "$F5_TOOLS/$1" ]; then
            optional "$1 in $F5_TOOLS" "$setup"
        elif [ "$(sha256 "$F5_TOOLS/$1")" != "$2" ]; then
            missing "$1 in $F5_TOOLS" "It is another version. $setup"
        else
            ok "$1 in $F5_TOOLS"
        fi
    }
    . tools/soundbox.sh
    soundbox=$F5_TOOLS/$F5_SOUNDBOX_DIR
    if [ ! -d "$soundbox" ]; then
        optional "Soundbox SDK in $soundbox" "$setup"
    elif verify_soundbox "$F5_TOOLS"; then
        ok "Soundbox SDK in $soundbox"
    else
        missing "Soundbox SDK in $soundbox" "Move the directory aside and run tools/setup.sh."
    fi
    library micro-ecc/uECC.c "$F5_UECC_C_SHA256"
    library micro-ecc/uECC.h "$F5_UECC_H_SHA256"
fi

echo "To run the tests and the linter:"
if ! "$PYTHON" -c 'import sys; sys.exit(sys.version_info < (3, 11))' 2>/dev/null; then
    optional "Python 3.11 or later: $PYTHON" "Install it, or pass PYTHON=. make verify and the check targets need it."
else
    ok "$("$PYTHON" --version 2>&1): $PYTHON"
    if "$PYTHON" -c 'import capstone, pytest, unicorn' 2>/dev/null; then
        ok "capstone, pytest and unicorn"
    else
        optional "capstone, pytest and unicorn" "Run make venv. The check targets need them."
    fi
    if [ "${OS:-}" != Windows_NT ]; then
        if "$PYTHON" -c 'import elftools, pi32v2_emu' 2>/dev/null; then
            ok "pyelftools and pi32v2-emu"
        else
            optional "pyelftools and pi32v2-emu" "Run make venv. si/ needs them to build and to test."
        fi
    fi
fi
if "$CLANG_TIDY" --version >/dev/null 2>&1; then
    ok "clang-tidy: $CLANG_TIDY"
else
    optional "clang-tidy: $CLANG_TIDY" "Install it, or pass CLANG_TIDY=. make lint needs it."
fi
if "$CLANG_FORMAT" --version 2>/dev/null | grep -qwF "$F5_CLANG_FORMAT_VERSION"; then
    ok "clang-format $F5_CLANG_FORMAT_VERSION: $CLANG_FORMAT"
else
    optional "clang-format $F5_CLANG_FORMAT_VERSION: $CLANG_FORMAT" "Run make venv. make format needs it."
fi

exit $failed
