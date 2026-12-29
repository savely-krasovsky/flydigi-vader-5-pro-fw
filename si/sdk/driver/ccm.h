#ifndef SI_CCM_H
#define SI_CCM_H

#include <stdint.h>

/* The BR23 DMA port accepts one authenticated header byte. Both directions
 * return all four result words, independent of the requested MIC length. */
typedef enum { CCM_TRANSMIT, CCM_RECEIVE } CcmDirection;

void ccm_transfer(const uint8_t key[16], const uint8_t nonce[13], const uint8_t *header,
                  unsigned header_size, uint8_t *plain, unsigned length, uint8_t *cipher,
                  uint8_t result[16], unsigned mic_length, CcmDirection direction);

#endif
