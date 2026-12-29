#ifndef SI_BLUETOOTH_CONTROLLER_UPDATE_H
#define SI_BLUETOOTH_CONTROLLER_UPDATE_H

/* The controller task forwards both update requests to the application. */
typedef enum { UPDATE_BLUETOOTH = 0x5a05, UPDATE_LE_TEST = 0x5a09 } UpdateMode;

void mode_update(UpdateMode mode);

#endif
