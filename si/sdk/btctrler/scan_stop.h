#ifndef SI_SCAN_STOP_H
#define SI_SCAN_STOP_H

/* Link manager requests and internal radio transitions have separate
 * entry points. Both paths release the same scan resources. */
void radio_cancel_page_scan(void);
void radio_cancel_inquiry_scan(void);
void radio_stop_page_scan(void);
void radio_stop_inquiry_scan(void);

#endif
