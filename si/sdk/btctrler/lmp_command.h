#ifndef SI_LMP_COMMAND_H
#define SI_LMP_COMMAND_H

#include "sdk/btctrler/lmp.h"
#include <stdbool.h>
#include <stdint.h>

void lmp_command(const uint32_t *arguments);
void lmp_connection_command(const uint32_t *arguments);
LmpConnection *lmp_by_address(const uint8_t *address);

void lmp_remote_name(const uint8_t *address, uint8_t repetition);
void lmp_page(bool name_request, const uint8_t *address, uint8_t repetition, uint32_t offset);
void lmp_cancel_page(void);

#endif
