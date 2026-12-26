# BR23 SDK identification

Build the reference HID project with the public JieLi SDK to compare its
library revisions. All generated files and original archives stay under
`work/`. This experiment has no dependency on the SI firmware link.

From the repository root, after [SI setup](../../README.md#tools-and-reference),

```sh
git clone --no-checkout https://github.com/Jieli-Tech/fw-AC63_BT_SDK.git work/si/ac63
python3 si/research/sdk/build.py work/si/ac63
```

The builder reads Git objects at [pinned revisions](releases.json). The
first two AC63 tags lack BR23. Each of the remaining fifteen releases is
built in a new temporary tree. For one build use `--version 0.4.0`. Use
`--tools /path/to/pi32v2` to test another compiler, and a separate `--out`
directory to keep results. The script uses the SDK's HID target, compiler
options and archives. It stops after the LTO link. It never calls a device
download script.

The only source configuration change is to disable `CONFIG_DEBUG_ENABLE`
in the example. This lets LTO remove calls to the empty logging functions.
For an unmodified logging configuration use `--debug`. In release 2.0.0,
`syscfg_file_open` then grows from 14 to 36 bytes and `_vm_write` from 588
to 604. Matching a length alone does not establish an implementation.

For each version, `build.json` records the SDK revision and SHA-256 digests
of the compiler, linker plugin and four main archives. The SDK's ELF, LTO
object, resolution list, map and build log are private local outputs.
The archives contain compiler IR. Code generated from a member in isolation
can differ from the same code linked with the application.
