#ifndef SI_CATALOG_H
#define SI_CATALOG_H

#include "bluetooth/commands.h"
#include "bluetooth/le_packet.h"
#include "driver/spi_pins.h"
#include "driver/spi_regs.h"
#include "driver/wakeup.h"
#include "reconstruction/literals.h"
#include "reconstruction/report_catalog.h"
#include "storage/address.h"
#include "switch/calibration.h"
#include "switch/report.h"
#include "switch/subcommand.h"

/* BR23 addresses small constants from a common base. The objects are
 * defined by their respective drivers and protocol implementations.
 * The linker lays them out in this order in all three builds. */
typedef struct {
    char address_fields[2], word_field[2], opcode_only[2];
    uint8_t rfcomm_channel[2];
    FirmwareLiterals literals;
    char max_length_fields[6], lmp_block_fields[6], feature_fields[6];
    uint16_t sco_lengths[3];
    char remote_version_fields[6], remote_page_fields[6], remote_feature_fields[6];
    char page_complete_fields[6], local_name_fields[6], dongle_name[7], sdfile_name[7];
    char sniff_fields[7], name_complete_fields[7], local_version_fields[7];
    char feature_page_fields[7];
    uint8_t vibration_capabilities[8];
    char usb_msd_name[8];
    HciCommand hci_commands[HCI_DESCRIPTOR_COUNT];
    char blank_name[8], gamepad_name[8];
    uint8_t wake_pc[8];
    char key_request_fields[8], esco_fields[8], extended_fields[8];
    char name_fragment_fields[8], extended_features_fields[8], inquiry_fields[8];
    uint32_t directory_offsets[2];
    char stack_name[8];
    uint8_t configuration_headers[2][9], hid_input_reply[9];
    char core_name[9], timer_name[9], qos_fields[9], user_name[10], autotest_fields[10];
    char synchronous_fields[10];
    uint8_t test_pattern[10];
    char update_name[10], sd_root[11], le_worker_name[11], calibration_fields[11];
    uint8_t xbox_buttons[12], simple_buttons[12];
    AddressSlot address_slots[3];
    Spi *spi_ports[SPI_COUNT];
    void (*spi_mux[SPI_COUNT])(int);
    uint8_t wake_pb[12];
    uint32_t erase_masks[3];
    unsigned erase_commands[3];
    char extended_inquiry_fields[12];
    uint8_t touch_input_id[12], touch_output_id[12], word_reply[12];
    uint8_t gamepad_appearance[12];
    char bt_main_name[12], primary_image[13];
    uint8_t fallback_name[13];
    char secondary_image[14];
    uint8_t hid_handle[14], pnp_handle[14], hid_information[14], found_gatt[14];
    uint8_t found_gap[14], service_missing[14];
    char switch_name[15];
    SerialLiterals serial_literals;
    uint8_t configuration_reply[15], gamepad_configuration[15], profile_serial_reply[16];
    uint32_t pll_outputs[4];
    uint8_t wake_pa[16], pairing_features[16], serial_service[16], serial_notify[16];
    uint8_t serial_write[16], disconnect_response[17], smp_address_reply[17];
    uint8_t hid_group[17], battery_group[17], touch_group[17], pnp_value[17];
    uint8_t xinput_device[18], switch_device[18], switch_buttons[18], both_handles[18];
    uint8_t battery_value[18], gatt_values[18], first_contact[18], second_contact[18];
    uint8_t third_contact[18], preferred_parameters[18], empty_search[19];
    uint8_t battery_include[19], service_descriptors[19], serial_descriptors[19];
    uint8_t input_descriptors[19], gamepad_descriptors[19], block_descriptors[19];
    uint8_t identify_descriptors[19], uart_descriptors[19];
    uint8_t third_contact_descriptors[19], first_contact_descriptors[19];
    uint8_t second_contact_descriptors[19], profile_descriptors[19];
    uint8_t output_descriptors[19], descriptor_reply[19], input_capabilities[20];
    char address_path[20];
    uint8_t empty_attributes[20], smp_central_reply[20], product_id[20];
    uint8_t image_block_name[20];
    AdvertisedName advertised_name;
    uint8_t configure_request[21], connect_response[21], feature_response[21];
    uint8_t host_advertisement[22], configure_response[23], serial_groups[23];
    uint8_t image_identity_name[23], manufacturer_name[24];
    UserCalibration user_defaults;
    char xbox_name[25];
    uint8_t fixed_response[25], version_values[25], usb_serial[26];
    uint8_t smp_identity_reply[26], smp_encryption_reply[26], smp_random_reply[26];
    uint8_t smp_confirm_reply[26];
    char config_path[28];
    uint8_t usb_product[30], empty_report[30], uart_group[31], profile_group[31];
    uint8_t image_group[31], serial_group[31], hid_interface[32], device_name[32];
    uint8_t serial_reply[32], uart_rx[32], uart_tx[32], profile_value[32];
    uint8_t device_values[32], input_values[32], output_values[32], gap_values[32];
    uint8_t disk_inquiry[36], usb_manufacturer[38], usb_os_string[40];
    uint8_t xinput_compatible_id[40], xinput_product[42];
    uint32_t rcon[11];
    WakeConfig wake_profiles[2];
    SpiRoutes spi_routes[SPI_COUNT];
    SwitchReply pairing_reply, command_reply, device_reply, mcu_reply;
    SwitchReport standard_report;
    uint8_t touch_values[53], image_values[53], gamepad_values[53];
    uint8_t hid_feature_reply[64];
    unsigned timer_divisors[16];
    uint8_t baud_reply[64], confirm_reply[64];
    ReportCatalog reports;
} FirmwareCatalog;

_Static_assert(offsetof(FirmwareCatalog, rfcomm_channel) == 6 &&
                   offsetof(FirmwareCatalog, literals) == 8 &&
                   offsetof(FirmwareCatalog, configure_request) == 2100 &&
                   offsetof(FirmwareCatalog, opcode_only) == 4 &&
                   offsetof(FirmwareCatalog, page_complete_fields) == 302 &&
                   offsetof(FirmwareCatalog, esco_fields) == 716 &&
                   offsetof(FirmwareCatalog, core_name) == 799 &&
                   offsetof(FirmwareCatalog, synchronous_fields) == 846 &&
                   offsetof(FirmwareCatalog, test_pattern) == 856 &&
                   offsetof(FirmwareCatalog, xbox_buttons) == 909 &&
                   offsetof(FirmwareCatalog, simple_buttons) == 921 &&
                   offsetof(FirmwareCatalog, spi_ports) == 948 &&
                   offsetof(FirmwareCatalog, spi_mux) == 960 &&
                   offsetof(FirmwareCatalog, bt_main_name) == 1068 &&
                   offsetof(FirmwareCatalog, switch_buttons) == 1530 &&
                   offsetof(FirmwareCatalog, rcon) == 3260 &&
                   offsetof(FirmwareCatalog, spi_routes) == 3400 &&
                   offsetof(FirmwareCatalog, timer_divisors) == 3916 &&
                   offsetof(FirmwareCatalog, baud_reply) == 3980 &&
                   offsetof(FirmwareCatalog, reports) == 4108 &&
                   offsetof(FirmwareCatalog, reports.factory_defaults) == 4358 &&
                   offsetof(FirmwareCatalog, reports.crc8_table) == 5973 &&
                   offsetof(FirmwareCatalog, reports.sbox) == 6229,
               "BR23 merged constant table");

extern const FirmwareCatalog catalog;

#endif
