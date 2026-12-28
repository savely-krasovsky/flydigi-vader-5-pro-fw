#!/bin/sh
# Build the factory image of the SI companion, which the differential tests
# compare with, from the tag si-reconstruction-v1:
#
#   si/tools/reference.sh work/si-reconstruction-v1.bin
#
# The ELF goes next to it, with the symbols of the same image. Needs Linux
# x86-64 and what tools/setup.sh and make venv install. "make diff" runs it when
# the image is missing. A relative path counts from the root of the checkout.
set -eu
output=$1
cd "$(dirname "$0")/../.."
. tools/toolchain.env
tag=si-reconstruction-v1
# SI 3.6.0.5 as Flydigi ships it.
factory=a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c

if ! git rev-parse -q --verify "$tag^{commit}" >/dev/null; then
    echo "No tag $tag here. Fetch it: git fetch origin tag $tag" >&2
    exit 1
fi
tools=$(cd "${F5_TOOLS:-work/toolchain}" && pwd)
clang=$tools/jieli-linux-toolchains-$F5_JIELI_VERSION/pi32v2/bin/clang
for part in "$clang" "$tools/br23/btctrler.a" "$tools/micro-ecc/uECC.c"; do
    [ -f "$part" ] || { echo "No $part. Run tools/setup.sh" >&2; exit 1; }
done
python=${PYTHON:-work/venv/bin/python}
case $python in
    */*) python=$(cd "$(dirname "$python")" && pwd)/${python##*/} ;;
esac

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git archive -o "$tmp/si.tar" "$tag" si
tar -xf "$tmp/si.tar" -C "$tmp"
# The tag looks for the libraries in one directory of its own and checks their
# hashes.
mkdir -p "$tmp/work/si/lib"
cp "$tools"/br23/*.a "$tmp/work/si/lib"
cp -r "$tools/micro-ecc" "$tmp/work/si/lib"
# The options and variables of the make that runs this script are not meant for
# the tag's Makefile.
unset MAKEFLAGS MFLAGS
make -C "$tmp/si" -s -j"$(nproc)" SDK=1 OUT=out/sdk PI32_CLANG="$clang" PYTHON="$python" \
    out/sdk/layout.bin
echo "$factory  $tmp/si/out/sdk/layout.bin" | sha256sum -c --quiet -
mkdir -p "$(dirname "$output")"
cp "$tmp/si/out/sdk/layout.elf" "${output%.bin}.elf"
cp "$tmp/si/out/sdk/layout.bin" "$output"
echo "Reference: $output"
