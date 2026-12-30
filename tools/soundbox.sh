# Sourced by setup.sh and doctor.sh after toolchain.env.
# Check the two installed libraries by name, then every file in the sparse
# checkout, including its relative path. An extra header can shadow an SDK one.
verify_soundbox() (
    cd "$1" || exit 1
    printf '%s  %s\n' "$F5_BR23_CONTROLLER_SHA256" "$F5_BR23_DIR/btctrler.a" \
        "$F5_BR23_TOOLBOX_SHA256" "$F5_BR23_DIR/$F5_BR23_TOOLBOX" | sha256sum -c --quiet - || exit 1
    cd "$F5_SOUNDBOX_DIR" || exit 1
    [ -z "$(find . ! -type d ! -type f -print -quit)" ] || exit 1
    digest=$(find . -type f -print0 | LC_ALL=C sort -z | xargs -0r sha256sum | sha256sum)
    [ "${digest%% *}" = "$F5_SOUNDBOX_SHA256" ]
)
