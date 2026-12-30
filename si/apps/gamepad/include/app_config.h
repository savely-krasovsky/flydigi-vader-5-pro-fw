#ifndef SI_GAMEPAD_APP_CONFIG_H
#define SI_GAMEPAD_APP_CONFIG_H

/* The controller shares these pools with the radio DMA engine. */
#define CONFIG_BT_TX_BUFF_SIZE (3 * 1024)
#define CONFIG_BT_RX_BUFF_SIZE (12 * 1024)

#define VM_MAX_SIZE_CONFIG (16 * 1024)

#endif
