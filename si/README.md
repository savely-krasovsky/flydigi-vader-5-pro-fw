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

The tag `si-reconstruction-v1` reproduces the factory application byte for byte.
[Current tests](../docs/testing.md#the-si-companion) compare behaviour against
the application [rebuilt from that tag](tools/reference.sh). The original
container in Space Station 4.2.2.3 is `app/firmware/bin/controller/f5/5.0/si_chip_V3605.ufw`
(SHA-256 `4634d9594dbea7ed1bd981a791489e8c4352279842f86e84f60c336662eccb53`).

## Layers

[The gamepad](apps/gamepad/) follows the [AC63 HID project](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/tree/00efdd41b474a85c259bbab5ce1992e54df3a354/apps/hid).
It selects the board in [board/br23](apps/gamepad/board/br23/), sets task
priorities in [app_main.c](apps/gamepad/app_main.c) and supplies the library
settings in [lib_config](apps/gamepad/lib_config/). [The linter](tools/check-layers.py)
checks that application code uses only [public SDK headers](sdk/include_lib/).

See [building with another SDK or application](../docs/building.md#si-and-the-br23-sdk),
[flash layout](../docs/architecture.md#si) and [the SPI protocol](../docs/protocol.md#main-and-si).
