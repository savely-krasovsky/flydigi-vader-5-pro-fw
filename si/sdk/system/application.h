#ifndef SI_APPLICATION_H
#define SI_APPLICATION_H

#include "kernel/message.h"
#include "system/app_core.h"

extern struct application applications[], applications_end[];

void application_start(void);
void application_message(const Message *message);
int application_switch(struct intent *intent);

#endif
