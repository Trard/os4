#include "ipc.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static int sum_line(const char *position, long long *sum)
{
    *sum = 0;
    int has_numbers = 0;
    while (*position) {
        while (isspace((unsigned char)*position))
            position++;
        if (!*position)
            break;
        char *end;
        errno = 0;
        long number = strtol(position, &end, 10);
        if (end == position || errno == ERANGE || number < INT_MIN || number > INT_MAX)
            return -1;
        if (*end && !isspace((unsigned char)*end))
            return -1;
        if ((number > 0 && *sum > LLONG_MAX - number) ||
            (number < 0 && *sum < LLONG_MIN - number))
            return -1;
        *sum += number;
        has_numbers = 1;
        position = end;
    }
    return has_numbers ? 0 : -1;
}

static int write_sum(Message *msg, FILE *output)
{
    long long sum;
    if (sum_line(msg->line, &sum) == -1) {
        msg->type = INVALID;
        return 0;
    }
    if (fprintf(output, "%lld\n", sum) < 0 || fflush(output) == EOF) {
        perror("Writing result");
        return -1;
    }
    msg->type = OK;
    return 0;
}

static int run_child(int fd, FILE *output)
{
    sigset_t requests;
    sigemptyset(&requests);
    sigaddset(&requests, SIGUSR1);
    pid_t parent = getppid();
    fprintf(stderr, "Child PID %ld\n", (long)getpid());
    if (kill(parent, SIGUSR2) == -1) {
        perror("kill");
        return -1;
    }

    while (wait_signal(&requests) == SIGUSR1) {
        struct stat file;
        if (fstat(fd, &file) == -1) {
            perror("fstat");
            return -1;
        }
        if (file.st_size <= (off_t)sizeof(Message) || (uintmax_t)file.st_size > SIZE_MAX) {
            fprintf(stderr, "Invalid mapping size\n");
            return -1;
        }
        size_t size = (size_t)file.st_size;
        Message *msg = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (msg == MAP_FAILED) {
            perror("mmap");
            return -1;
        }
        int stop = msg->type == STOP;
        int result = 0;
        if (!stop)
            result = write_sum(msg, output);
        if (munmap(msg, size) == -1) {
            perror("munmap");
            return -1;
        }
        if (stop || result == -1)
            return result;
        if (kill(parent, SIGUSR2) == -1) {
            perror("kill");
            return -1;
        }
    }
    return -1;
}

int main(int argc, char *argv[])
{
    if (argc != 3) {
        fprintf(stderr, "Usage: child <inherited-fd> <output-file>\n");
        return 1;
    }
    char *end;
    errno = 0;
    long number = strtol(argv[1], &end, 10);
    if (errno || end == argv[1] || *end || number < 0 || number > INT_MAX) {
        fprintf(stderr, "Invalid file descriptor\n");
        return 1;
    }
    sigset_t blocked;
    if (sigprocmask(SIG_BLOCK, NULL, &blocked) == -1) {
        perror("sigprocmask");
        return 1;
    }
    if (!sigismember(&blocked, SIGUSR1) || !sigismember(&blocked, SIGUSR2)) {
        fprintf(stderr, "Start the lab using ./parent\n");
        return 1;
    }
    FILE *output = fopen(argv[2], "w");
    if (!output) {
        perror("Opening output file");
        return 1;
    }
    int fd = (int)number;
    int result = run_child(fd, output);
    if (fclose(output) == EOF) {
        perror("Closing output file");
        result = -1;
    }
    if (close(fd) == -1) {
        perror("close");
        result = -1;
    }
    return result == 0 ? 0 : 1;
}
