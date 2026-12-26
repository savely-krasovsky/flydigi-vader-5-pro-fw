# Vader 5 Pro radio and USB receiver

Firmware for the two Telink B80 chips: the radio processor of the controller in
[controller/](controller) and the USB receiver in [dongle/](dongle). What both
build is in [common/](common). See
[Architecture](../docs/architecture.md) for how they work and
[Testing](../docs/testing.md#the-telink-images) for the tests in [tests/](tests).

The [quick start](../README.md#build) sets up all three images. For these two
alone, from the top of the repository:

```sh
make -j4 TARGET=controller   # out/controller/F5-RF-dev.bin
make -j4 TARGET=dongle       # out/dongle/F5-Dongle-dev.bin
make check TARGET=dongle
make lint TARGET=dongle
```

`make` inside `telink/` works too and builds `TARGET` into `telink/out`.
