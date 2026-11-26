#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <string.h>
#include "common.h"

static pid_t pid1 = -1;
static pid_t pid2 = -1;

static int children_alive(void *arg){
    (void)arg;

    if (waitpid(pid1, NULL, WNOHANG) != 0)
        return 0;

    if (waitpid(pid2, NULL, WNOHANG) != 0)
        return 0;

    return 1;
}

static void abort_all(channel_t *chan1, channel_t *chan2, channel_t *chan3){
    if (pid1 > 0){
        kill(pid1, SIGTERM);
        waitpid(pid1, NULL, 0);
    }

    if (pid2 > 0){
        kill(pid2, SIGTERM);
        waitpid(pid2, NULL, 0);
    }

    chan_destroy(chan1);
    chan_destroy(chan2);
    chan_destroy(chan3);
}

int main(void){
    char base[NAME_LEN];
    snprintf(base, sizeof(base), "/lab3_%ld", (long)getpid());

    channel_t chan1;
    channel_t chan2;
    channel_t chan3;

    if (chan_create(&chan1, base, 1) == -1){
        perror("chan1");
        return 1;
    }

    if (chan_create(&chan2, base, 2) == -1){
        perror("chan2");
        chan_destroy(&chan1);
        return 1;
    }

    if (chan_create(&chan3, base, 3) == -1){
        perror("chan3");
        chan_destroy(&chan1);
        chan_destroy(&chan2);
        return 1;
    }

    pid1 = fork();

    if (pid1 == -1){
        perror("fork child1");
        abort_all(&chan1, &chan2, &chan3);
        return 1;
    }

    if (pid1 == 0){

        execl("./child1", "child1", base, (char *)NULL);

        perror("execl child1");
        _exit(1);
    }

    pid2 = fork();

    if (pid2 == -1){
        perror("fork child2");
        abort_all(&chan1, &chan2, &chan3);
        return 1;
    }

    if (pid2 == 0){

        execl("./child2", "child2", base, (char *)NULL);

        perror("execl child2");
        _exit(1);
    }

    char *line = NULL;
    size_t size = 0;
    ssize_t length;

    while ((length = getline(&line, &size, stdin)) != -1){

        size_t written_total = 0;

        while (written_total < (size_t)length){

            size_t part = (size_t)length - written_total;

            if (part > CHUNK_SIZE)
                part = CHUNK_SIZE;

            uint32_t flags = 0;

            if (written_total + part == (size_t)length)
                flags = FLAG_EOL;

            if (chan_send(&chan1, line + written_total, (uint32_t)part, flags, children_alive, NULL) == -1){
                perror("write chan1");
                free(line);
                abort_all(&chan1, &chan2, &chan3);
                return 1;
            }

            written_total += part;

            char result[CHUNK_SIZE];
            uint32_t result_length;
            uint32_t result_flags;

            if (chan_recv(&chan2, result, &result_length, &result_flags, children_alive, NULL) == -1){
                perror("read chan2");
                free(line);
                abort_all(&chan1, &chan2, &chan3);
                return 1;
            }

            fwrite(result, 1, result_length, stdout);
        }

        fflush(stdout);
    }

    free(line);

    if (chan_send(&chan1, NULL, 0, FLAG_EOF, children_alive, NULL) == -1){
        perror("write chan1 EOF");
        abort_all(&chan1, &chan2, &chan3);
        return 1;
    }

    if (waitpid(pid1, NULL, 0) == -1){
        perror("waitpid child1");
        return 1;
    }

    if (waitpid(pid2, NULL, 0) == -1){
        perror("waitpid child2");
        return 1;
    }

    chan_destroy(&chan1);
    chan_destroy(&chan2);
    chan_destroy(&chan3);

    return 0;
}
