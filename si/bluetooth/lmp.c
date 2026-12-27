#include "bluetooth/lmp.h"
#include "reconstruction/catalog.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/lmp_opcode.h"
#include "system/task.h"
#include <string.h>

enum { DETACH = 7, SETUP_COMPLETE = 49, ESCAPE_4 = 127 };
enum { SETUP_SENT = 1 << 2 };

LmpConnection connections[BR_EDR_LINKS];

void lmp_reset_connections(void)
{
    for (LmpConnection *link = connections; link < connections + BR_EDR_LINKS; ++link)
        memset(link, 0, sizeof *link);
}

void lmp_detach(LmpConnection *connection, uint8_t reason)
{
    if (!connection->link || connection->state & DETACH_SENT)
        return;
    connection->state |= DETACH_SENT;
    connection->error = reason;
    lmp_request(connection, literals.opcode_reason, DETACH << 1, reason);
    task_delay(20);
}

void lmp_setup_complete(LmpConnection *connection)
{
    if (connection->state & SETUP_SENT)
        return;
    connection->state |= SETUP_SENT;
    lmp_request(connection, opcode_only, SETUP_COMPLETE << 1);
}

LmpConnection *lmp_find(RadioLink *link)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->link == link)
            return c;
    return NULL;
}

const char feature_fields[] = "1C008";
const char extended_fields[] = "b04C008";

_Static_assert(sizeof feature_fields == sizeof catalog.feature_fields &&
                   sizeof extended_fields == sizeof catalog.extended_fields,
               "Classic feature request formats");

void lmp_request_features(LmpConnection *connection)
{
    lmp_request(connection, catalog.feature_fields, LMP_FEATURES_REQUEST, hci_info.features[0]);
}

void lmp_request_version(LmpConnection *connection)
{
    enum { VERSION_REQ = 37 };
    lmp_request(connection, literals.version_fields, VERSION_REQ << 1, hci_info.lmp_version,
                hci_info.manufacturer, hci_info.lmp_subversion);
}

void lmp_request_extended_features(LmpConnection *connection)
{
    enum { FEATURES_REQ_EXT = 3 };
    lmp_request(connection, catalog.extended_fields, ESCAPE_4 << 1, FEATURES_REQ_EXT, 1, 1,
                hci_info.features[1]);
}

void lmp_read_version(unsigned handle)
{
    lmp_request_version(lmp_by_handle(handle));
}
