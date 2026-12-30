#ifndef SI_GAMEPAD_BT_TASK_H
#define SI_GAMEPAD_BT_TASK_H

/* The initial indicator period is also set when entering dongle mode. */
enum { CONNECT_INTERVAL = 25 };

void bluetooth_task(void);

#endif
