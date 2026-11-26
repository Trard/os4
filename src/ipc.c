#include "ipc.h"

#include <errno.h>
#include <stdio.h>

int wait_signal(const sigset_t *signals)
{
    int signo;
    do {
        signo = sigwaitinfo(signals, NULL);
    } while (signo == -1 && errno == EINTR);
    if (signo == -1)
        perror("sigwaitinfo");
    return signo;
}
