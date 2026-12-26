#!/bin/sh
# Extract only the application to the ignored test directory.
set -eu
if [ "$#" -gt 1 ]; then
    echo "Usage: sh $0 [si_chip_V3605.ufw]" >&2
    exit 2
fi
input=${1-}
case "$input" in
    /*|'') ;;
    *) input="$PWD/$input" ;;
esac
cd "$(dirname "$0")/../.."
out=work/si
mkdir -p "$out"
tmp=$(mktemp -d "$out/reference.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
if [ -z "$input" ]; then
    repo=https://github.com/AltMugen/flydigi-vader-5-pro-stock-firmware
    input=$tmp/image.ufw
    curl -fsSL --retry 3 "$repo/releases/download/stock-7.2.2.8/SI-3.6.0.5.ufw" -o "$input"
fi
echo "4634d9594dbea7ed1bd981a791489e8c4352279842f86e84f60c336662eccb53  $input" | sha256sum -c -

rev=0a5b12db0ef38f3042acffbe2452730a37fd2405
curl -fsSL --retry 3 "https://codeload.github.com/kagaimiq/jl-misctools/tar.gz/$rev" -o "$tmp/jl.tar.gz"
echo "ef7cc2eaea6058c91f6956f2b55aa920aefb5b916e92461a4e569e500a7b217e  $tmp/jl.tar.gz" | sha256sum -c -
tar -xzf "$tmp/jl.tar.gz" -C "$tmp" --strip-components=1
# Keep the unpacker's output and other members private and temporary.
"${PYTHON:-work/si/venv/bin/python}" "$tmp/firmware/fwunpack_newfw.py" --dirname "$tmp/fw" "$input" >/dev/null
app=$tmp/fw/files/app.bin
echo "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c  $app" | sha256sum -c -
mv "$app" "$out/app.bin"
echo "SI 3.6.0.5 reference: $out/app.bin"
