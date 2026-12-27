/* BR23 dispatches the ten channel records in registry order. */
. = ALIGN(4);
tws_channels = .;
KEEP(*(.rodata.tws_transport_channels))
KEEP(*(.rodata.tws_sbc_channel))
KEEP(*(.rodata.tws_keys_channel))
KEEP(*(.rodata.tws_peer_channels))
KEEP(*(.rodata.tws_media_channel))
KEEP(*(.rodata.tws_control_channels))
tws_channels_end = .;
ASSERT(tws_sbc_channel == tws_channels + 4 * 28 &&
       tws_keys_channel == tws_channels + 5 * 28 &&
       tws_media_channel == tws_channels + 7 * 28 &&
       tws_channels_end == tws_channels + 10 * 28, "TWS channel order");
