#include "ipc.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

static int wait_reply(const sigset_t *replies)
{
    int signo = wait_signal(replies);
    if (signo == SIGCHLD)
        fprintf(stderr, "Child exited before replying\n");
    return signo == SIGUSR2 ? 0 : -1;
}

static int send_command(int fd, pid_t child, const sigset_t *replies,
                        const char *line, size_t length)
{
    size_t size = sizeof(Message) + length + 1;
    if (size > INT64_MAX) {
        fprintf(stderr, "Command too long\n");
        return -1;
    }
    if (ftruncate(fd, size) == -1) {
        perror("ftruncate");
        return -1;
    }
    Message *msg = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (msg == MAP_FAILED) {
        perror("mmap");
        return -1;
    }

    if (line)
        memcpy(msg->line, line, length);
    msg->line[length] = '\0';
    msg->type = line ? SUM : STOP;

    int result = kill(child, SIGUSR1);
    if (result == -1)
        perror("kill");
    else if (line)
        result = wait_reply(replies);
    if (result == 0 && line) {
        const char *reply = "Child: OK";
        if (msg->type != OK)
            reply = "Child: ERROR: invalid integers or sum overflow";
        if (puts(reply) == EOF || fflush(stdout) == EOF) {
            perror("stdout");
            result = -1;
        }
    }
    if (munmap(msg, size) == -1) {
        perror("munmap");
        result = -1;
    }
    return result;
}

static int run_parent(int fd, pid_t child, const sigset_t *replies)
{
    if (wait_reply(replies) == -1)
        return -1;
    fprintf(stderr, "Parent PID %ld. Enter integers, one command per line. Ctrl+D to finish.\n",
            (long)getpid());

    char *line = NULL;
    size_t capacity = 0;
    ssize_t length;
    while ((length = getline(&line, &capacity, stdin)) >= 0) {
        if (memchr(line, '\0', length)) {
            fprintf(stderr, "Invalid input: embedded NUL\n");
            continue;
        }
        if (send_command(fd, child, replies, line, length) == -1) {
            free(line);
            return -1;
        }
    }
    free(line);
    if (ferror(stdin) || !feof(stdin)) {
        perror("getline");
        return -1;
    }
    return send_command(fd, child, replies, NULL, 0);
}

static int start(int fd, const char *filename)
{
    sigset_t replies, blocked;
    sigemptyset(&replies);
    sigaddset(&replies, SIGUSR2);
    sigaddset(&replies, SIGCHLD);
    blocked = replies;
    sigaddset(&blocked, SIGUSR1);
    struct sigaction action = { .sa_handler = SIG_DFL, .sa_flags = SA_NOCLDSTOP };
    sigemptyset(&action.sa_mask);
    if (sigprocmask(SIG_BLOCK, &blocked, NULL) == -1 ||
        sigaction(SIGCHLD, &action, NULL) == -1) {
        perror("signal setup");
        return -1;
    }

    pid_t parent = getpid();
    pid_t child = fork();
    if (child == -1) {
        perror("fork");
        return -1;
    }
    if (child == 0) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) == -1) {
            perror("prctl");
            _exit(1);
        }
        if (getppid() != parent)
            _exit(1);
        char descriptor[32];
        snprintf(descriptor, sizeof(descriptor), "%d", fd);
        execl("./child", "child", descriptor, filename, (char *)NULL);
        perror("execl ./child");
        _exit(1);
    }

    int result = run_parent(fd, child, &replies);
    if (result == -1 && kill(child, SIGKILL) == -1 && errno != ESRCH)
        perror("kill child");
    int status;
    while (waitpid(child, &status, 0) == -1) {
        if (errno == EINTR)
            continue;
        perror("waitpid");
        return -1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return -1;
    return result;
}

int main()
{
    fprintf(stderr, "Output filename: ");
    char *filename = NULL;
    size_t capacity = 0;
    if (getline(&filename, &capacity, stdin) == -1) {
        free(filename);
        if (feof(stdin))
            return 0;
        perror("getline");
        return 1;
    }
    size_t newline_index = strcspn(filename, "\r\n");
    filename[newline_index] = '\0';
    char path[] = "/tmp/os4-XXXXXX";
    int fd = mkstemp(path);
    int result = -1;
    if (fd == -1) {
        perror("mkstemp");
    } else {
        if (unlink(path) == -1)
            perror("unlink");
        else
            result = start(fd, filename);
        if (close(fd) == -1) {
            perror("close");
            result = -1;
        }
    }
    free(filename);
    return result == 0 ? 0 : 1;
}
