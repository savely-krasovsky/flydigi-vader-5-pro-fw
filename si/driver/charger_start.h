#ifndef SI_CHARGER_START_H
#define SI_CHARGER_START_H

struct DeviceNode;

int charger_start(const struct DeviceNode *node, const void *config);

#endif
