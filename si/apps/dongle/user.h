#ifndef SI_USER_H
#define SI_USER_H

extern const char user_name[];

/* Messages of the user task. */
enum { USER_START = 0x400001, USER_TICK = 0x400003, USER_STOP = 0x400007 };

void user_task(void *arg);
void shutdown_signal(void);

#endif
