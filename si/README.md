# Vader 5 Pro SI

SI is the JieLi AC695X (BR23) that Main calls the display board. This is
a reconstruction of firmware 3.6.0.5. Flydigi's exact SDK revision is unknown.

**Do not flash `si.bin`.** It is a raw application for the emulator. We have
no update container or tested recovery procedure for this chip.

## Build

Run these commands from the repository root after the [Linux setup](../docs/building.md#linux).

```sh
make TARGET=si             # out/si/si.bin
make -j4 check TARGET=si
make -j4 diff TARGET=si
```

The build uses [AC695N Soundbox 0.0.6](../docs/building.md#si-and-the-br23-sdk)
with [SI patches](sdk/patches/series). [The SDK tree](sdk/) also contains
reconstructed code, including the scheduler and Bluetooth stack.
[The tests](../docs/testing.md#the-si-companion) compare its behaviour with
the factory application [rebuilt byte for byte](tools/reference.sh) from
`si-reconstruction-v1` using AC63 0.4.0. The original
container in Space Station 4.2.2.3 is `app/firmware/bin/controller/f5/5.0/si_chip_V3605.ufw`
(SHA-256 `4634d9594dbea7ed1bd981a791489e8c4352279842f86e84f60c336662eccb53`).

## Layers

[The SI application](apps/dongle/) follows the BR23 [Dongle example](https://github.com/PING020903/AC695N-jieli--demo-GamePad/tree/1c0acc969cd89b8285404361c92a0d5c74f7aeab/sdk/apps/dongle).
Here `dongle` is the JieLi project name. The [USB receiver](../telink/dongle/) uses Telink.
The [board](apps/dongle/board/br23/), [task table](apps/dongle/app_main.c)
and [library settings](apps/dongle/log_config/) stay with the application
when the [SDK](sdk/) changes. [The linter](tools/check-layers.py) checks
that the gamepad uses only [public SDK headers](sdk/include_lib/).

See [building with another SDK or application](../docs/building.md#si-and-the-br23-sdk),
[flash layout](../docs/architecture.md#si) and [the SPI protocol](../docs/protocol.md#main-and-si).
