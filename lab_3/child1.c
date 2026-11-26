#include "common.h"
#include <ctype.h>

static int parent_alive(void *arg){
    return getppid() == *(pid_t *)arg;
}

int main(int argc, char **argv){
    if (argc != 2) {
        fprintf(stderr, "usage: %s <name>\n", argv[0]);
        return 2;
    }

    pid_t parent = getppid();
    channel_t in, out;

    if (chan_open(&in, argv[1], 1) == -1) return 1;       /* parent -> child1 */
    if (chan_open(&out, argv[1], 3) == -1) { chan_close(&in); return 1; } /* child1 -> child2 */

    char buf[CHUNK_SIZE];
    int rc = 0;

    for (;;) {
        uint32_t len, flags;

        if (chan_recv(&in, buf, &len, &flags, parent_alive, &parent) == -1) {
            perror("child1: recv");
            rc = 1;
            break;
        }

        for (uint32_t i = 0; i < len; i++)
            buf[i] = (char)tolower((unsigned char)buf[i]);

        if (chan_send(&out, buf, len, flags, parent_alive, &parent) == -1) {
            perror("child1: send");
            rc = 1;
            break;
        }

        if (flags & FLAG_EOF) break;
    }

    chan_close(&in);
    chan_close(&out);
    return rc;
}
