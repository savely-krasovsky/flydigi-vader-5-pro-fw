#ifndef SI_LMP_REPLY_H
#define SI_LMP_REPLY_H

#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_opcode.h"

/* The four answers of LMP. They repeat the number of the request without the
 * transaction bit, and an extended one with its escape opcode. */
static inline void lmp_accept(LmpConnection *connection, enum LmpOpcode request)
{
    lmp_response(connection, "11", LMP_ACCEPTED, request >> 1);
}

static inline void lmp_reject(LmpConnection *connection, enum LmpOpcode request, unsigned reason)
{
    lmp_response(connection, "111", LMP_REJECTED, request >> 1, reason);
}

static inline void lmp_accept_extended(LmpConnection *connection, enum LmpExtendedOpcode request)
{
    lmp_response(connection, "b04", LMP_ESCAPE_EXTENDED, LMP_EXT_ACCEPTED, LMP_ESCAPE_EXTENDED >> 1,
                 request);
}

static inline void lmp_reject_extended(LmpConnection *connection, enum LmpExtendedOpcode request,
                                       unsigned reason)
{
    lmp_response(connection, "b05", LMP_ESCAPE_EXTENDED, LMP_EXT_REJECTED, LMP_ESCAPE_EXTENDED >> 1,
                 request, reason);
}

#endif
