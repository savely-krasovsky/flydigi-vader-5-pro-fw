#ifndef SI_LMP_FEATURE_H
#define SI_LMP_FEATURE_H

/* Bits of the LMP feature mask, Core Specification, volume 2, part C, 3.3.
 * Each group names the page and the octet that it belongs to. */

/* Page 0, octet 0 */
enum { FEATURE_3_SLOTS = 1 << 0, FEATURE_5_SLOTS = 1 << 1, FEATURE_ROLE_SWITCH = 1 << 5 };

/* Page 0, octet 5 */
enum { ESCO_2_MBPS = 1 << 5, ESCO_3_MBPS = 1 << 6 };

/* Page 0, octet 6 */
enum { FEATURE_SIMPLE_PAIRING = 1 << 3 };

/* Page 0, octet 7 */
enum { FEATURE_ENHANCED_POWER_CONTROL = 1 << 2, FEATURE_EXTENDED = 1 << 7 };

/* Page 1, octet 0 */
enum { HOST_SIMPLE_PAIRING = 1 << 0 };

#endif
