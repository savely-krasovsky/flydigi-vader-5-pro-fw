#ifndef SI_BLUETOOTH_DISPATCH_H
#define SI_BLUETOOTH_DISPATCH_H

#include "bluetooth/worker.h"

extern const char local_feature_fields[];
void controller_process(Worker *worker);
void hci_command_status(uint16_t opcode, int status);

/* HCI group handlers return zero for an unsupported command. */
int classic_link_control(uint16_t opcode, uint8_t *parameters);
int classic_link_policy(uint16_t opcode, uint8_t *parameters);
int classic_baseband_command(uint16_t opcode, uint8_t *parameters);
void classic_reset(void);
int le_link_control(uint16_t opcode, uint8_t *parameters);
void le_reset(void);

#endif
