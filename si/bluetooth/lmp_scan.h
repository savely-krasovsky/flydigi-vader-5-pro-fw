#ifndef SI_LMP_SCAN_H
#define SI_LMP_SCAN_H

#include <stdbool.h>
#include <stdint.h>

void lmp_inquiry_complete(void);
void lmp_cancel_inquiry_scan(void);
void lmp_cancel_page_scan(void);
void lmp_scan_enable(uint8_t mode);
void lmp_remote_name(const uint8_t *address, uint8_t repetition);
void lmp_page(bool name_request, const uint8_t *address, uint8_t repetition, uint32_t offset);
void lmp_page_complete(const uint8_t *address, int reason);
void lmp_cancel_page(void);
uint8_t lmp_name_pending(void);

#endif
