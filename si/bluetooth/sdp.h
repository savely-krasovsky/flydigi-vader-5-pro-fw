#ifndef SI_SDP_H
#define SI_SDP_H

#include <stdint.h>

/* Send the next part of the records of a service. response is one of
 * SDP_ATTRIBUTE_REPLY and SDP_SEARCH_ATTRIBUTE_REPLY. */
void sdp_attributes(unsigned service, uint8_t response);

#endif
