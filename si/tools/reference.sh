#!/bin/sh
# Build the factory image of the SI companion, which the differential tests
# compare with, from the tag si-reconstruction-v1:
#
#   sh si/tools/reference.sh work/si-reconstruction-v1.bin
#
# The ELF goes next to it, with the symbols of the same image. Needs Linux
# x86-64 and what tools/setup.sh and make venv install. "make diff" runs it when
# the image is missing. REF_TOOLS selects the compiler and any locally
# available inputs. Relative paths count from the checkout root.
set -eu
output=$1
cd "$(dirname "$0")/../.."
tag=si-reconstruction-v1
# SI 3.6.0.5 as Flydigi ships it.
factory=a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c

if ! git rev-parse -q --verify "$tag^{commit}" >/dev/null; then
    echo "No tag $tag here. Fetch it: git fetch origin tag $tag" >&2
    exit 1
fi
tools=$(cd "${REF_TOOLS:-${F5_TOOLS:-work/toolchain}}" && pwd)
python=${PYTHON:-work/venv/bin/python}
case $python in
    */*) python=$(cd "$(dirname "$python")" && pwd)/${python##*/} ;;
esac

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git archive -o "$tmp/si.tar" "$tag" si
tar -xf "$tmp/si.tar" -C "$tmp"
# The tag downloads missing files and checks all five hashes. Seed its
# directory with matching local copies so an SDK upgrade cannot replace
# the reference inputs and an unchanged installation works offline.
lib=$tmp/work/si/lib
mkdir -p "$lib/micro-ecc"
for part in br23/btctrler.a br23/crypto_toolbox_Osize.a \
            micro-ecc/uECC.c micro-ecc/uECC.h micro-ecc/LICENSE.txt; do
    [ -f "$tools/$part" ] || continue
    hash=$(awk -v key="${part##*/}_SHA" '$1 == key {print $3}' "$tmp/si/sdk/Makefile.inc")
    actual=$(sha256sum "$tools/$part")
    if [ "${actual%% *}" = "$hash" ]; then
        cp "$tools/$part" "$lib/${part#br23/}"
    fi
done
# Let the tag's Makefile choose its compiler version in the selected directory.
unset MAKEFLAGS MFLAGS PI32_CLANG
make -C "$tmp/si" -s -j"$(nproc)" SDK=1 OUT=out/sdk F5_TOOLS="$tools" PYTHON="$python" \
    out/sdk/layout.bin
echo "$factory  $tmp/si/out/sdk/layout.bin" | sha256sum -c --quiet -
mkdir -p "$(dirname "$output")"
cp "$tmp/si/out/sdk/layout.elf" "${output%.bin}.elf"
cp "$tmp/si/out/sdk/layout.bin" "$output"
echo "Reference: $output"
