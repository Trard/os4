#ifndef IPC_H
#define IPC_H

#include <signal.h>
#include <stdatomic.h>

enum message_type { SUM, STOP, OK, INVALID };

typedef struct message {
    atomic_int type;
    char line[];
} Message;

int wait_signal(const sigset_t *signals);

#endif
