#ifndef SI_BLUETOOTH_PACKET_TYPE_H
#define SI_BLUETOOTH_PACKET_TYPE_H

/* The type field of a BR/EDR packet header. An ACL or a synchronous link at an
 * enhanced rate gives the same codes to other packets. */
enum BasicPacket {
    PACKET_NULL = 0,
    PACKET_POLL = 1,
    PACKET_FHS = 2,
    PACKET_DM1 = 3,
    PACKET_DH1 = 4,
    PACKET_HV1 = 5,
    PACKET_HV2 = 6,
    PACKET_HV3 = 7,
    PACKET_EV3 = 7,
    PACKET_DV = 8,
    PACKET_AUX1 = 9,
    PACKET_DM3 = 10,
    PACKET_DH3 = 11,
    PACKET_EV4 = 12,
    PACKET_EV5 = 13,
    PACKET_DM5 = 14,
    PACKET_DH5 = 15,
};

enum EnhancedPacket {
    PACKET_2_DH1 = 4,
    PACKET_2_EV3 = 6,
    PACKET_3_EV3 = 7,
    PACKET_3_DH1 = 8,
    PACKET_2_DH3 = 10,
    PACKET_3_DH3 = 11,
    PACKET_2_EV5 = 12,
    PACKET_3_EV5 = 13,
    PACKET_2_DH5 = 14,
    PACKET_3_DH5 = 15,
};

#endif
