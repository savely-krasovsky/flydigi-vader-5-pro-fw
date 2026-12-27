#ifndef SI_LITERALS_H
#define SI_LITERALS_H

#include <stddef.h>
#include <stdint.h>

/* HCI transmits sixteen bytes starting at a four-byte PIN in the BR23
 * constant pool. Model the complete objects that overlap that read so
 * the command encoder stays within a single C object in both links. */
typedef struct {
    uint8_t pin[4];
    char uart[5], plnk[5];
    uint8_t wake_pd[5];
} SharedLiterals;

_Static_assert(offsetof(SharedLiterals, uart) == 4 && offsetof(SharedLiterals, plnk) == 9 &&
                   offsetof(SharedLiterals, wake_pd) == 14 && sizeof(SharedLiterals) == 19,
               "BR23 PIN reply and adjacent literals");

/* The SDK groups clock names, service formats and short descriptors in a
 * shared read-only pool. Grouping makes all interior pointers agree. */
typedef struct {
    char sd_clock_name[3];
    char vm_name[3];
    char pairing_number_fields[3];
    char switch_fields[3];
    char peer_scan_fields[3];
    char interval_window[3];
    char handle_slots_fields[3];
    char vendor_fields[3];
    char local_address_fields[3];
    char byte_word_fields[3];
    char opcode_reason[3];
    char byte_handle_fields[3];
    char device_class_fields[3];
    uint8_t language_id[4];
    uint8_t mode_sense[4];
    char sd_names[2][4];
    uint32_t le_features;
    uint8_t pll_prescalers[4];
    uint8_t pll_postscalers[4];
    char lsb_clock_name[4];
    char spi_clock_name[4];
    char adc_clock_name[4];
    char system_clock[4];
    char app_volume[4];
    char res_volume[4];
    char ll_feature_fields[4];
    char unsniff_fields[4];
    char extended_reject_fields[4];
    char offset_fields[4];
    char sco_fields[4];
    char accept_sco_fields[4];
    char test_fields[4];
    char buffer_size_fields[4];
    char remove_sco_fields[4];
    char power_fields[4];
    char role_fields[4];
    char ll_vendor_fields[4];
    char remove_esco_fields[4];
    char command_status_fields[4];
    char status_fields[4];
    char byte_two_words[4];
    char inquiry_access_fields[4];
    char byte_handle_word[4];
    SharedLiterals pin_reply;
    char ll_length_fields[5];
    char mode_fields[5];
    char four_bytes[5];
    char accept_esco_fields[5];
    char version_fields[5];
    char enhanced_power_fields[5];
    char supported_command_fields[5];
    char block_fields[5];
    char local_feature_fields[5];
    uint8_t erased_address[6];
    char mcpwm_clock_name[6];
    char timer_clock_name[6];
    char channel_fields[6];
} FirmwareLiterals;

_Static_assert(sizeof(FirmwareLiterals) == 252 && offsetof(FirmwareLiterals, system_clock) == 80 &&
                   offsetof(FirmwareLiterals, byte_handle_word) == 160 &&
                   offsetof(FirmwareLiterals, pin_reply) == 164 &&
                   offsetof(FirmwareLiterals, timer_clock_name) == 240,
               "BR23 literal pool");
extern const FirmwareLiterals literals;

#endif
