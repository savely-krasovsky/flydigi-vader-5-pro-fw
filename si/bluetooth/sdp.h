#ifndef SI_SDP_H
#define SI_SDP_H

#include <stdint.h>

/* Called by the ACL receiver for attribute and search-attribute replies. */
void sdp_attributes(unsigned service, uint8_t response);

#endif
