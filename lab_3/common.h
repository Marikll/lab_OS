#ifndef COMMON_H
#define COMMON_H

#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CHUNK_SIZE 4096    
#define NAME_LEN   64
#define FLAG_EOL   1u     
#define FLAG_EOF   2u    

typedef struct {
    uint32_t len;
    uint32_t flags;
    char     data[CHUNK_SIZE];
} message_t;

typedef struct {
    message_t *msg;
    sem_t *full;  
    sem_t *empty;  
    char shm_name[NAME_LEN];
    char full_name[NAME_LEN];
    char empty_name[NAME_LEN];
} channel_t;

typedef int (*alive_fn)(void *);

static inline int make_names(channel_t *ch, const char *base, int idx) {
    int a = snprintf(ch->shm_name,   NAME_LEN, "%s_shm%d",   base, idx);
    int b = snprintf(ch->full_name,  NAME_LEN, "%s_full%d",  base, idx);
    int c = snprintf(ch->empty_name, NAME_LEN, "%s_empty%d", base, idx);
    if (a < 0 || b < 0 || c < 0 || a >= NAME_LEN || b >= NAME_LEN || c >= NAME_LEN) {
        fprintf(stderr, "error: name is too long\n");
        return -1;
    }
    ch->msg = NULL;
    ch->full = ch->empty = SEM_FAILED;
    return 0;
}

static inline void chan_close(channel_t *ch) {
    if (ch->msg != NULL && ch->msg != MAP_FAILED) munmap(ch->msg, sizeof(message_t));
    if (ch->full != SEM_FAILED)  sem_close(ch->full);
    if (ch->empty != SEM_FAILED) sem_close(ch->empty);
    ch->msg = NULL;
    ch->full = ch->empty = SEM_FAILED;
}

static inline void chan_destroy(channel_t *ch) {
    chan_close(ch);
    sem_unlink(ch->full_name);
    sem_unlink(ch->empty_name);
    shm_unlink(ch->shm_name);
}

static inline int chan_create(channel_t *ch, const char *base, int idx) {
    if (make_names(ch, base, idx) == -1) return -1;

    shm_unlink(ch->shm_name);
    sem_unlink(ch->full_name);
    sem_unlink(ch->empty_name);

    int fd = shm_open(ch->shm_name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd == -1) { perror("shm_open"); return -1; }

    if (ftruncate(fd, sizeof(message_t)) == -1) {
        perror("ftruncate");
        close(fd);
        chan_destroy(ch);
        return -1;
    }

    void *p = mmap(NULL, sizeof(message_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);                     
    if (p == MAP_FAILED) {
        perror("mmap");
        chan_destroy(ch);
        return -1;
    }
    ch->msg = p;
    memset(ch->msg, 0, sizeof(message_t));

    ch->full = sem_open(ch->full_name, O_RDWR | O_CREAT | O_EXCL, 0600, 0);
    if (ch->full == SEM_FAILED) { perror("sem_open full"); chan_destroy(ch); return -1; }

    ch->empty = sem_open(ch->empty_name, O_RDWR | O_CREAT | O_EXCL, 0600, 1);
    if (ch->empty == SEM_FAILED) { perror("sem_open empty"); chan_destroy(ch); return -1; }

    return 0;
}

static inline int chan_open(channel_t *ch, const char *base, int idx){
    if (make_names(ch, base, idx) == -1) return -1;

    int fd = shm_open(ch->shm_name, O_RDWR, 0);
    if (fd == -1) { perror("shm_open"); return -1; }

    void *p = mmap(NULL, sizeof(message_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) { perror("mmap"); return -1; }
    ch->msg = p;

    ch->full = sem_open(ch->full_name, 0);
    if (ch->full == SEM_FAILED) { perror("sem_open full"); chan_close(ch); return -1; }

    ch->empty = sem_open(ch->empty_name, 0);
    if (ch->empty == SEM_FAILED) { perror("sem_open empty"); chan_close(ch); return -1; }

    return 0;
}

static inline int sem_wait_alive(sem_t *s, alive_fn alive, void *arg) {
    for (;;) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 200000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }

        if (sem_timedwait(s, &ts) == 0) return 0;
        if (errno == EINTR) continue;
        if (errno == ETIMEDOUT) {
            if (alive != NULL && !alive(arg)) { errno = ECONNRESET; return -1; }
            continue;
        }
        return -1;
    }
}

static inline int chan_send(channel_t *ch, const char *data, uint32_t len, uint32_t flags, alive_fn alive, void *arg) {
    if (len > CHUNK_SIZE) { errno = EMSGSIZE; return -1; }
    if (sem_wait_alive(ch->empty, alive, arg) == -1) return -1;
    ch->msg->len = len;
    ch->msg->flags = flags;
    if (len > 0) memcpy(ch->msg->data, data, len);
    return sem_post(ch->full);
}

static inline int chan_recv(channel_t *ch, char *buf, uint32_t *len, uint32_t *flags, alive_fn alive, void *arg) {
    if (sem_wait_alive(ch->full, alive, arg) == -1) return -1;
    uint32_t l = ch->msg->len;
    if (l > CHUNK_SIZE) { sem_post(ch->empty); errno = EMSGSIZE; return -1; }
    *len = l;
    *flags = ch->msg->flags;
    if (l > 0) memcpy(buf, ch->msg->data, l);
    return sem_post(ch->empty);
}

#endif
