#include "common.h"

static int parent_alive(void *arg)
{
    return getppid() == *(pid_t *)arg;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <name>\n", argv[0]);
        return 2;
    }

    pid_t parent = getppid();
    channel_t in, out;

    if (chan_open(&in, argv[1], 3) == -1) return 1;       
    if (chan_open(&out, argv[1], 2) == -1) { chan_close(&in); return 1; } 

    char buf[CHUNK_SIZE];
    int previous_space = 0;    
    int rc = 0;

    for (;;) {
        uint32_t len, flags;

        if (chan_recv(&in, buf, &len, &flags, parent_alive, &parent) == -1) {
            perror("child2: recv");
            rc = 1;
            break;
        }

        uint32_t w = 0;
        for (uint32_t r = 0; r < len; r++) {
            if (buf[r] == ' ') {
                if (!previous_space) {
                    buf[w++] = buf[r];
                    previous_space = 1;
                }
            } else {
                buf[w++] = buf[r];
                previous_space = 0;
            }
        }
        if (flags & FLAG_EOL) previous_space = 0; 

        if (chan_send(&out, buf, w, flags, parent_alive, &parent) == -1) {
            perror("child2: send");
            rc = 1;
            break;
        }

        if (flags & FLAG_EOF) break;
    }

    chan_close(&in);
    chan_close(&out);
    return rc;
}
