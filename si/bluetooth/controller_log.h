#ifndef SI_BLUETOOTH_CONTROLLER_LOG_H
#define SI_BLUETOOTH_CONTROLLER_LOG_H

#include "system/log.h"

extern const uint8_t log_tag_const_i_HCI_LMP;
#define HCI_LMP_INFO(...) BR23_INFO(log_tag_const_i_HCI_LMP, __VA_ARGS__)

#endif
