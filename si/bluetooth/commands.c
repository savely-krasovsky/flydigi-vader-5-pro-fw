#include "bluetooth/commands.h"
#include "reconstruction/catalog.h"
#include "reconstruction/literals.h"
#include "bluetooth/format.h"

#pragma const_seg(".bt_stack_const")
static const char create_fields[] = "B21121";
static const char handle_byte[] = "H1";
static const char address_only[] = "B";
static const char address_byte[] = "B1";
static const char address_key[] = "BP";
static const char address_pin[] = "B1P";
static const char handle_word[] = "H2";
static const char handle_only[] = "H";
static const char address_caps[] = "B111";
static const char event_mask[] = "44";
static const char name_field[] = "N";
static const char class_field[] = "3";
static const char extended_response[] = "1E";
static const char advertising_parameters[] = "22111B11";
static const char advertising_data[] = "1LV";
static const char handle_key[] = "HP";
#pragma const_seg()

const char handle_four_words[] = "H2222";
const char word_field[] = "2";
const char opcode_only[] = "1";
const char extended_features_fields[] = "1H11c08";

_Static_assert(sizeof extended_features_fields == sizeof catalog.extended_features_fields,
               "Extended features descriptor");

const HciCommand create_connection = {0x0405, create_fields};

const HciCommand hci_commands[HCI_DESCRIPTOR_COUNT] = {
    [DISCONNECT] = {0x0406, handle_byte},
    [ACCEPT_CONNECTION] = {0x0409, address_byte},
    [LINK_KEY_REPLY] = {0x040b, address_key},
    [LINK_KEY_NEGATIVE_REPLY] = {0x040c, address_only},
    [PIN_CODE_REPLY] = {0x040d, address_pin},
    [CHANGE_PACKET_TYPE] = {0x040f, handle_word},
    [REQUEST_AUTHENTICATION] = {0x0411, handle_only},
    [SET_CONNECTION_ENCRYPTION] = {0x0413, handle_byte},
    [IO_CAPABILITY_REPLY] = {0x042b, address_caps},
    [USER_CONFIRMATION_REPLY] = {0x042c, address_only},
    [SNIFF_MODE] = {0x0803, handle_four_words},
    [WRITE_LINK_POLICY] = {0x080d, handle_word},
    [WRITE_DEFAULT_LINK_POLICY] = {0x080f, word_field},
    [SET_EVENT_MASK] = {0x0c01, event_mask},
    [HCI_RESET] = {0x0c03, ""},
    [WRITE_LOCAL_NAME] = {0x0c13, name_field},
    [READ_LOCAL_NAME] = {0x0c14, ""},
    [WRITE_ACCEPT_TIMEOUT] = {0x0c16, word_field},
    [WRITE_PAGE_TIMEOUT] = {0x0c18, word_field},
    [WRITE_SCAN_ENABLE] = {0x0c1a, opcode_only},
    [WRITE_PAGE_SCAN_ACTIVITY] = {0x0c1c, literals.interval_window},
    [WRITE_INQUIRY_SCAN_ACTIVITY] = {0x0c1e, literals.interval_window},
    [WRITE_DEVICE_CLASS] = {0x0c24, class_field},
    [WRITE_INQUIRY_SCAN_TYPE] = {0x0c43, opcode_only},
    [WRITE_INQUIRY_MODE] = {0x0c45, opcode_only},
    [WRITE_PAGE_SCAN_TYPE] = {0x0c47, opcode_only},
    [WRITE_EXTENDED_INQUIRY_RESPONSE] = {0x0c52, extended_response},
    [WRITE_SIMPLE_PAIRING_MODE] = {0x0c56, opcode_only},
    [WRITE_INQUIRY_TX_POWER] = {0x0c5b, opcode_only},
    [READ_LOCAL_VERSION] = {0x1001, ""},
    [READ_BUFFER_SIZE] = {0x1005, ""},
    [READ_BT_ADDRESS] = {0x1009, ""},
    [LE_SET_EVENT_MASK] = {0x2001, event_mask},
    [LE_READ_BUFFER_SIZE] = {0x2002, ""},
    [LE_SET_ADV_PARAMETERS] = {0x2006, advertising_parameters},
    [LE_SET_ADV_DATA] = {0x2008, advertising_data},
    [LE_SET_SCAN_RESPONSE] = {0x2009, advertising_data},
    [LE_SET_ADV_ENABLE] = {0x200a, opcode_only},
    [LE_LONG_TERM_KEY_REPLY] = {0x201a, handle_key},
};

_Static_assert(sizeof hci_commands == 312, "HCI descriptors");
