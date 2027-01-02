#ifndef SI_LINK_POLICY_H
#define SI_LINK_POLICY_H

#include <stdint.h>

/* HCI opcodes of the link policy group. */
enum HciPolicyCommand {
    HCI_SNIFF_MODE = 0x0803,
    HCI_EXIT_SNIFF = 0x0804,
    HCI_PARK_MODE = 0x0805,
    HCI_EXIT_PARK = 0x0806,
    HCI_QOS_SETUP = 0x0807,
    HCI_ROLE_DISCOVERY = 0x0809,
    HCI_SWITCH_ROLE = 0x080b,
    HCI_READ_LINK_POLICY = 0x080c,
    HCI_WRITE_LINK_POLICY = 0x080d,
    HCI_READ_DEFAULT_POLICY = 0x080e,
    HCI_WRITE_DEFAULT_POLICY = 0x080f,
    HCI_FLOW_SPECIFICATION = 0x0810,
    HCI_SNIFF_SUBRATING = 0x0811,
};

int classic_link_policy(uint16_t opcode, uint8_t *parameters);

#endif
