#ifndef SI_LMP_OPCODE_H
#define SI_LMP_OPCODE_H

/* The controller passes the first octet with the transaction bit cleared.
 * An Accepted or Not Accepted payload carries the unshifted opcode. */
enum LmpOpcode {
    LMP_NAME_REQUEST = 1 << 1,
    LMP_NAME_RESPONSE = 2 << 1,
    LMP_ACCEPTED = 3 << 1,
    LMP_REJECTED = 4 << 1,
    LMP_CLOCK_OFFSET_REQUEST = 5 << 1,
    LMP_CLOCK_OFFSET_RESPONSE = 6 << 1,
    LMP_DETACH = 7 << 1,
    LMP_IN_RAND = 8 << 1,
    LMP_COMB_KEY = 9 << 1,
    LMP_AU_RAND = 11 << 1,
    LMP_SRES = 12 << 1,
    LMP_TEMP_KEY = 14 << 1,
    LMP_ENCRYPTION_MODE_REQUEST = 15 << 1,
    LMP_KEY_SIZE_REQUEST = 16 << 1,
    LMP_START_ENCRYPTION = 17 << 1,
    LMP_STOP_ENCRYPTION = 18 << 1,
    LMP_SWITCH_REQUEST = 19 << 1,
    LMP_SNIFF_REQUEST = 23 << 1,
    LMP_UNSNIFF_REQUEST = 24 << 1,
    LMP_INCREASE_POWER = 31 << 1,
    LMP_DECREASE_POWER = 32 << 1,
    LMP_MAX_POWER = 33 << 1,
    LMP_MIN_POWER = 34 << 1,
    LMP_AUTO_RATE = 35 << 1,
    LMP_PREFERRED_RATE = 36 << 1,
    LMP_VERSION_REQUEST = 37 << 1,
    LMP_VERSION_RESPONSE = 38 << 1,
    LMP_FEATURES_REQUEST = 39 << 1,
    LMP_FEATURES_RESPONSE = 40 << 1,
    LMP_QUALITY_OF_SERVICE_REQUEST = 42 << 1,
    LMP_SCO_LINK_REQUEST = 43 << 1,
    LMP_REMOVE_SCO_LINK_REQUEST = 44 << 1,
    LMP_MAX_SLOTS = 45 << 1,
    LMP_MAX_SLOTS_REQUEST = 46 << 1,
    LMP_TIMING_REQUEST = 47 << 1,
    LMP_TIMING_RESPONSE = 48 << 1,
    LMP_SETUP_COMPLETE = 49 << 1,
    LMP_HOST_CONNECTION_REQUEST = 51 << 1,
    LMP_SLOT_OFFSET = 52 << 1,
    LMP_SUPERVISION_TIMEOUT = 55 << 1,
    LMP_TEST_ACTIVATE = 56 << 1,
    LMP_TEST_CONTROL = 57 << 1,
    LMP_KEY_SIZE_MASK_REQUEST = 58 << 1,
    LMP_KEY_SIZE_MASK_RESPONSE = 59 << 1,
    LMP_SET_AFH = 60 << 1,
    LMP_ENCAPSULATED_HEADER = 61 << 1,
    LMP_ENCAPSULATED_PAYLOAD = 62 << 1,
    LMP_SIMPLE_PAIRING_CONFIRM = 63 << 1,
    LMP_SIMPLE_PAIRING_NUMBER = 64 << 1,
    LMP_DHKEY_CHECK = 65 << 1,
    LMP_ESCAPE_1 = 124 << 1,
    LMP_ESCAPE_2 = 125 << 1,
    LMP_ESCAPE_VENDOR = 126 << 1,
    LMP_ESCAPE_EXTENDED = 127 << 1,
};

/* An extended opcode follows the escape octet, without a transaction bit. */
enum LmpExtendedOpcode {
    LMP_EXT_ACCEPTED = 1,
    LMP_EXT_REJECTED = 2,
    LMP_EXT_FEATURES_REQUEST = 3,
    LMP_EXT_FEATURES_RESPONSE = 4,
    LMP_EXT_PACKET_TABLE = 11,
    LMP_EXT_ESCO_REQUEST = 12,
    LMP_EXT_REMOVE_ESCO = 13,
    LMP_EXT_CLASSIFICATION_REQUEST = 16,
    LMP_EXT_SNIFF_SUBRATING = 21,
    LMP_EXT_PAUSE_ENCRYPTION = 23,
    LMP_EXT_RESUME_ENCRYPTION = 24,
    LMP_EXT_IO_REQUEST = 25,
    LMP_EXT_IO_RESPONSE = 26,
    LMP_EXT_NUMERIC_FAILED = 27,
    LMP_EXT_KEYPRESS = 30,
    LMP_EXT_POWER_REQUEST = 31,
    LMP_EXT_POWER_RESPONSE = 32,
};

/* These follow LMP_ESCAPE_VENDOR. They are private to the BR23 controller and
 * serve its test connection and the trim of its oscillator. */
enum LmpVendorOpcode {
    LMP_VENDOR_ACCEPTED = 1,
    LMP_VENDOR_REJECTED = 2,
    LMP_VENDOR_OFFSET_RESULT = 3,
    LMP_VENDOR_ADJUST_OFFSET = 99,
    LMP_VENDOR_TEST_CONNECTION = 100,
    LMP_VENDOR_101 = 101, /* Meaning unknown. The host gets an event. */
    LMP_VENDOR_UPDATE = 102,
    LMP_VENDOR_103 = 103, /* Meaning unknown. The host starts it. */
    LMP_VENDOR_104 = 104, /* Meaning unknown. The host gets an event. */
    LMP_VENDOR_SELF_TEST = 105,
    LMP_VENDOR_SELF_TEST_RESPONSE = 107,
    LMP_VENDOR_REPORT_TRIM = 120,
};

#endif
