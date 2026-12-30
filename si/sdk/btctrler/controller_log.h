#ifndef SI_BLUETOOTH_CONTROLLER_LOG_H
#define SI_BLUETOOTH_CONTROLLER_LOG_H

#include "btctrler/btcontroller_modules.h"
#include "kernel/log.h"

#define HCI_LMP_INFO(...) BR23_INFO(log_tag_const_i_HCI_LMP, __VA_ARGS__)

#endif
