#include "bluetooth/link_control.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "system/fault.h"

/* The first address dispatch is a short call across the two forwarding
 * entries and the adjacent Classic command handler. */
#pragma code_seg(".text.classic_lmp_code.link")

static inline void forward_request(LmpConnection *connection, const LmpRequest *request)
{
    if (!connection) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    lmp_process(connection, NULL, &request->opcode);
}

void lmp_address_request(const uint8_t *address, const LmpRequest *request)
{
    forward_request(lmp_by_address(address), request);
}

void lmp_handle_request(const uint8_t *parameters, const LmpRequest *request)
{
    unsigned handle = bt_read16(parameters, 0) & HANDLE_MASK;
    forward_request(lmp_by_handle(handle), request);
}
