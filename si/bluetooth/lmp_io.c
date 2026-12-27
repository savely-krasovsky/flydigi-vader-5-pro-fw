#pragma code_seg(".text.classic_lmp_code.common")
#include "bluetooth/lmp_receive.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/transport.h"
#include "driver/random.h"

static const char io_fields[] = "A111";

void lmp_receive_capability(LmpConnection *connection, const uint8_t *io)
{
    struct PairingState *pair = connection->pairing;
    pair->remote_capability = io[0];
    pair->remote_oob = io[1];
    pair->remote_authentication = io[2];
    pair->remote_key_size = 0;
    pair->protocol = 0;
    pair->passkey_bit = 0;
    lmp_emit_event(50, io_fields, connection->link->address, pair->remote_capability,
                   pair->remote_oob, pair->remote_authentication);
}

void lmp_random(uint8_t output[16])
{
    random_fill_words(output, 16);
}
