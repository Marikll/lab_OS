#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "protocol.h"

#define MAX_CLIENTS      256
#define MAX_GROUPS       64
#define MAX_OUT          (1024 * 1024)   /* предел очереди на отправку одному клиенту */
#define LOGIN_TIMEOUT    60              /* секунды на ввод логина */
#define CLOSE_TIMEOUT    5               /* секунды на досылку данных перед закрытием */

typedef struct {
    int    fd;                       
    int    closing;                    
    int    dead;                     
    char   login[MAX_LOGIN + 1];       
    char   peer[INET_ADDRSTRLEN + 8];
    time_t since;                     
    char   in[MAX_LINE + 1];          
    size_t in_len;
    char  *out;                     
    size_t out_len, out_off, out_cap;
} client_t;

typedef struct {
    int  used;
    char name[MAX_GROUP + 1];
    int  members[MAX_CLIENTS];     
    int  count;
} group_t;

static client_t clients[MAX_CLIENTS];
static group_t  groups[MAX_GROUPS];
static volatile sig_atomic_t stop_flag = 0;
static unsigned long stat_private = 0; 
static unsigned long stat_group = 0;   

static void on_signal(int sig) {
    (void)sig;
    stop_flag = 1;
}

static void log_line(const char *fmt, ...) {
    time_t t = time(NULL);
    struct tm tmv;
    char ts[16];
    va_list ap;

    localtime_r(&t, &tmv);
    strftime(ts, sizeof(ts), "%H:%M:%S", &tmv);
    printf("[%s] ", ts);

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);

    putchar('\n');
    fflush(stdout);
}

static void flush_client(int ci) {
    client_t *c = &clients[ci];

    if (c->fd < 0 || c->dead)
        return;

    while (c->out_off < c->out_len) {
        ssize_t n = send(c->fd, c->out + c->out_off, c->out_len - c->out_off, MSG_NOSIGNAL);

        if (n > 0) {
            c->out_off += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;              

        c->dead = 1;
        return;
    }

    c->out_len = c->out_off = 0;
    if (c->closing)
        c->dead = 1;
}

static void queue_raw(int ci, const char *data, size_t len) {
    client_t *c = &clients[ci];
    size_t pending;

    if (c->fd < 0 || c->dead)
        return;

    pending = c->out_len - c->out_off;

    if (pending + len > MAX_OUT) {   
        log_line("#%d (%s): очередь отправки переполнена, отключаем", ci, c->login);
        c->dead = 1;
        return;
    }

    if (c->out_off > 0 && c->out_len + len > c->out_cap) {
        memmove(c->out, c->out + c->out_off, pending);
        c->out_len = pending;
        c->out_off = 0;
    }

    if (c->out_len + len > c->out_cap) {
        size_t cap = c->out_cap ? c->out_cap : 1024;
        char *p;

        while (cap < c->out_len + len)
            cap *= 2;

        p = realloc(c->out, cap);
        if (p == NULL) {
            c->dead = 1;
            return;
        }
        c->out = p;
        c->out_cap = cap;
    }

    memcpy(c->out + c->out_len, data, len);
    c->out_len += len;
}

static void send_line(int ci, const char *fmt, ...) {
    char buf[MAX_SRV_LINE + 1];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, MAX_SRV_LINE, fmt, ap);
    va_end(ap);

    if (n < 0)
        return;
    if (n >= MAX_SRV_LINE)
        n = MAX_SRV_LINE - 1;

    buf[n++] = '\n';
    queue_raw(ci, buf, (size_t)n);
    flush_client(ci);
}

static int find_client(const char *login) {
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0 && !clients[i].dead && clients[i].login[0] != '\0' &&
            strcmp(clients[i].login, login) == 0)
            return i;
    return -1;
}

static int find_group(const char *name) {
    for (int i = 0; i < MAX_GROUPS; i++)
        if (groups[i].used && strcmp(groups[i].name, name) == 0)
            return i;
    return -1;
}

static int member_pos(const group_t *g, int ci) {
    for (int i = 0; i < g->count; i++)
        if (g->members[i] == ci)
            return i;
    return -1;
}

static void group_send(const group_t *g, int except, const char *line) {
    for (int i = 0; i < g->count; i++)
        if (g->members[i] != except)
            send_line(g->members[i], "%s", line);
}

static int group_remove(int gi, int ci) {
    group_t *g = &groups[gi];
    int pos = member_pos(g, ci);

    if (pos < 0)
        return 0;

    memmove(&g->members[pos], &g->members[pos + 1], (size_t)(g->count - pos - 1) * sizeof(int));
    g->count--;

    if (g->count == 0) {
        log_line("группа %s удалена (пуста)", g->name);
        g->used = 0;
    }
    return 1;
}

static char *skip_spaces(char *p){
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

static char *next_word(char **p) {
    char *s = skip_spaces(*p);
    char *w = s;

    if (*s == '\0') {
        *p = s;
        return NULL;
    }

    while (*s != '\0' && *s != ' ' && *s != '\t')
        s++;

    if (*s != '\0')
        *s++ = '\0';

    *p = s;
    return w;
}

static void sanitize(char *s) {
    for (; *s != '\0'; s++)
        if ((unsigned char)*s < 0x20 || *s == 0x7f)
            *s = ' ';
}

static void cmd_login(int ci, char *args) {
    client_t *c = &clients[ci];
    char *login = next_word(&args);

    if (c->login[0] != '\0') {
        send_line(ci, "ERR вы уже вошли как %s", c->login);
        return;
    }
    if (login == NULL || *skip_spaces(args) != '\0' || !valid_name(login, MAX_LOGIN)) {
        send_line(ci, "ERR логин: 1-%d символов из A-Z a-z 0-9 _ -", MAX_LOGIN);
        return;
    }
    if (find_client(login) >= 0) {
        send_line(ci, "ERR логин %s уже занят", login);
        return;
    }

    strcpy(c->login, login);
    log_line("#%d %s: вход как %s", ci, c->peer, c->login);
    send_line(ci, "OK добро пожаловать, %s", c->login);
}

static void cmd_msg(int ci, char *args) {
    char *to = next_word(&args);
    char *text = skip_spaces(args);
    int target;

    if (to == NULL || *text == '\0') {
        send_line(ci, "ERR формат: MSG <логин> <текст>");
        return;
    }
    if (strlen(text) > MAX_TEXT) {
        send_line(ci, "ERR сообщение длиннее %d байт", MAX_TEXT);
        return;
    }

    target = find_client(to);
    if (target < 0) {
        send_line(ci, "ERR пользователь %s не в сети", to);
        return;
    }

    sanitize(text);
    send_line(target, "MSG %s %s", clients[ci].login, text);
    stat_private++;
}

static void cmd_gcreate(int ci, char *args) {
    char *name = next_word(&args);
    int gi = -1;

    if (name == NULL || *skip_spaces(args) != '\0' || !valid_name(name, MAX_GROUP)) {
        send_line(ci, "ERR название группы: 1-%d символов из A-Z a-z 0-9 _ -", MAX_GROUP);
        return;
    }
    if (find_group(name) >= 0) {
        send_line(ci, "ERR группа %s уже существует", name);
        return;
    }

    for (int i = 0; i < MAX_GROUPS; i++)
        if (!groups[i].used) {
            gi = i;
            break;
        }
    if (gi < 0) {
        send_line(ci, "ERR достигнут предел числа групп (%d)", MAX_GROUPS);
        return;
    }

    memset(&groups[gi], 0, sizeof(groups[gi]));
    groups[gi].used = 1;
    strcpy(groups[gi].name, name);
    groups[gi].members[groups[gi].count++] = ci;

    log_line("%s создал группу %s", clients[ci].login, name);
    send_line(ci, "OK группа %s создана", name);
}

static void cmd_gjoin(int ci, char *args) {
    char *name = next_word(&args);
    char note[MAX_SRV_LINE];
    int gi;

    if (name == NULL || *skip_spaces(args) != '\0') {
        send_line(ci, "ERR формат: GJOIN <группа>");
        return;
    }

    gi = find_group(name);
    if (gi < 0) {
        send_line(ci, "ERR группы %s нет", name);
        return;
    }
    if (member_pos(&groups[gi], ci) >= 0) {
        send_line(ci, "ERR вы уже в группе %s", name);
        return;
    }

    snprintf(note, sizeof(note), "INFO %s вступил в группу %s", clients[ci].login, name);
    group_send(&groups[gi], -1, note);

    groups[gi].members[groups[gi].count++] = ci;
    log_line("%s вступил в группу %s", clients[ci].login, name);
    send_line(ci, "OK вы вступили в группу %s", name);
}

static void cmd_gleave(int ci, char *args) {
    char *name = next_word(&args);
    char note[MAX_SRV_LINE];
    int gi;

    if (name == NULL || *skip_spaces(args) != '\0') {
        send_line(ci, "ERR формат: GLEAVE <группа>");
        return;
    }

    gi = find_group(name);
    if (gi < 0 || member_pos(&groups[gi], ci) < 0) {
        send_line(ci, "ERR вы не состоите в группе %s", name);
        return;
    }

    group_remove(gi, ci);
    if (groups[gi].used) {
        snprintf(note, sizeof(note), "INFO %s покинул группу %s", clients[ci].login, name);
        group_send(&groups[gi], -1, note);
    }

    log_line("%s вышел из группы %s", clients[ci].login, name);
    send_line(ci, "OK вы покинули группу %s", name);
}

static void cmd_gmsg(int ci, char *args) {
    char *name = next_word(&args);
    char *text = skip_spaces(args);
    char line[MAX_SRV_LINE];
    int gi;

    if (name == NULL || *text == '\0') {
        send_line(ci, "ERR формат: GMSG <группа> <текст>");
        return;
    }
    if (strlen(text) > MAX_TEXT) {
        send_line(ci, "ERR сообщение длиннее %d байт", MAX_TEXT);
        return;
    }

    gi = find_group(name);
    if (gi < 0 || member_pos(&groups[gi], ci) < 0) {
        send_line(ci, "ERR вы не состоите в группе %s", name);
        return;
    }

    sanitize(text);
    snprintf(line, sizeof(line), "GMSG %s %s %s", name, clients[ci].login, text);
    group_send(&groups[gi], ci, line);
    stat_group += (unsigned long)(groups[gi].count - 1);
}

static void append_word(char *buf, size_t size, size_t *len, const char *word) {
    size_t w = strlen(word);

    if (*len + 1 + w + 4 >= size) {    
        if (*len + 4 < size) {
            memcpy(buf + *len, " ...", 4);
            *len += 4;
            buf[*len] = '\0';
        }
        return;
    }
    buf[(*len)++] = ' ';
    memcpy(buf + *len, word, w);
    *len += w;
    buf[*len] = '\0';
}

static void cmd_users(int ci) {
    char buf[MAX_SRV_LINE];
    size_t len = (size_t)snprintf(buf, sizeof(buf), "USERS");

    for (int i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0 && !clients[i].dead && clients[i].login[0] != '\0')
            append_word(buf, sizeof(buf), &len, clients[i].login);

    send_line(ci, "%s", buf);
}

static void cmd_groups(int ci) {
    char buf[MAX_SRV_LINE];
    size_t len = (size_t)snprintf(buf, sizeof(buf), "GROUPS");

    for (int i = 0; i < MAX_GROUPS; i++)
        if (groups[i].used)
            append_word(buf, sizeof(buf), &len, groups[i].name);

    send_line(ci, "%s", buf);
}

static void cmd_members(int ci, char *args) {
    char *name = next_word(&args);
    char buf[MAX_SRV_LINE];
    size_t len;
    int gi;

    if (name == NULL || *skip_spaces(args) != '\0') {
        send_line(ci, "ERR формат: MEMBERS <группа>");
        return;
    }

    gi = find_group(name);
    if (gi < 0) {
        send_line(ci, "ERR группы %s нет", name);
        return;
    }

    len = (size_t)snprintf(buf, sizeof(buf), "MEMBERS %s", name);
    for (int i = 0; i < groups[gi].count; i++)
        append_word(buf, sizeof(buf), &len, clients[groups[gi].members[i]].login);

    send_line(ci, "%s", buf);
}

static void process_line(int ci, char *line) {
    client_t *c = &clients[ci];
    char *p = line;
    char *cmd = next_word(&p);

    if (cmd == NULL)
        return;                         

    if (strcmp(cmd, "QUIT") == 0) {
        send_line(ci, "OK до свидания");
        c->closing = 1;
        c->since = time(NULL);
        flush_client(ci);
        return;
    }

    if (c->login[0] == '\0') {         
        if (strcmp(cmd, "LOGIN") == 0)
            cmd_login(ci, p);
        else
            send_line(ci, "ERR сначала выполните вход: LOGIN <логин>");
        return;
    }

    if      (strcmp(cmd, "LOGIN") == 0)   cmd_login(ci, p);
    else if (strcmp(cmd, "MSG") == 0)     cmd_msg(ci, p);
    else if (strcmp(cmd, "GCREATE") == 0) cmd_gcreate(ci, p);
    else if (strcmp(cmd, "GJOIN") == 0)   cmd_gjoin(ci, p);
    else if (strcmp(cmd, "GLEAVE") == 0)  cmd_gleave(ci, p);
    else if (strcmp(cmd, "GMSG") == 0)    cmd_gmsg(ci, p);
    else if (strcmp(cmd, "USERS") == 0)   cmd_users(ci);
    else if (strcmp(cmd, "GROUPS") == 0)  cmd_groups(ci);
    else if (strcmp(cmd, "MEMBERS") == 0) cmd_members(ci, p);
    else send_line(ci, "ERR неизвестная команда");
}

static void remove_client(int ci) {
    client_t *c = &clients[ci];
    char note[MAX_SRV_LINE];

    for (int gi = 0; gi < MAX_GROUPS; gi++) {
        if (groups[gi].used && group_remove(gi, ci) && groups[gi].used) {
            snprintf(note, sizeof(note), "INFO %s отключился и покинул группу %s",
                     c->login, groups[gi].name);
            group_send(&groups[gi], -1, note);
        }
    }

    if (c->login[0] != '\0')
        log_line("#%d %s: %s отключился", ci, c->peer, c->login);
    else
        log_line("#%d %s: отключился до входа", ci, c->peer);

    close(c->fd);
    free(c->out);
    memset(c, 0, sizeof(*c));
    c->fd = -1;
}

static void sweep_dead(void) {
    int any;

    do {                              
        any = 0;
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (clients[i].fd >= 0 && clients[i].dead) {
                remove_client(i);
                any = 1;
            }
    } while (any);
}

static void handle_read(int ci) {
    client_t *c = &clients[ci];
    size_t start = 0;
    ssize_t n = recv(c->fd, c->in + c->in_len, MAX_LINE - c->in_len, 0);

    if (n == 0) {
        c->dead = 1;
        return;
    }
    if (n < 0) {
        if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
            c->dead = 1;
        return;
    }

    c->in_len += (size_t)n;

    for (;;) {                
        char *nl = memchr(c->in + start, '\n', c->in_len - start);
        size_t len;

        if (nl == NULL)
            break;

        len = (size_t)(nl - (c->in + start));
        c->in[start + len] = '\0';
        if (len > 0 && c->in[start + len - 1] == '\r')
            c->in[start + len - 1] = '\0';

        if (!c->closing && !c->dead)
            process_line(ci, c->in + start);

        start += len + 1;
    }

    c->in_len -= start;
    memmove(c->in, c->in + start, c->in_len);

    if (c->in_len >= MAX_LINE && !c->closing && !c->dead) {
        send_line(ci, "ERR строка длиннее %d байт", MAX_LINE - 1);
        c->closing = 1;
        c->since = time(NULL);
        flush_client(ci);
    }
}

static void set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags != -1)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
}

static void accept_clients(int lfd) {
    for (int k = 0; k < 64; k++) {
        struct sockaddr_in addr;
        socklen_t alen = sizeof(addr);
        int fd = accept(lfd, (struct sockaddr *)&addr, &alen);
        int slot = -1;
        int one = 1;

        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED)
                continue;
            if (errno == EMFILE || errno == ENFILE) {
                perror("accept");
                usleep(10000);      
            } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("accept");
            }
            return;
        }

        set_nonblocking(fd);
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

        for (int i = 0; i < MAX_CLIENTS; i++)
            if (clients[i].fd < 0) {
                slot = i;
                break;
            }

        if (slot < 0) {
            const char msg[] = "ERR сервер переполнен\n";
            send(fd, msg, sizeof(msg) - 1, MSG_NOSIGNAL);
            close(fd);
            log_line("отказ: нет свободных слотов");
            continue;
        }

        memset(&clients[slot], 0, sizeof(clients[slot]));
        clients[slot].fd = fd;
        clients[slot].since = time(NULL);
        snprintf(clients[slot].peer, sizeof(clients[slot].peer), "%s:%u",
                 inet_ntoa(addr.sin_addr), (unsigned)ntohs(addr.sin_port));
        log_line("#%d %s: подключение", slot, clients[slot].peer);
    }
}

static void housekeeping(void) {
    time_t now = time(NULL);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        client_t *c = &clients[i];

        if (c->fd < 0 || c->dead)
            continue;

        if (c->closing && now - c->since > CLOSE_TIMEOUT) {
            c->dead = 1;
        } else if (!c->closing && c->login[0] == '\0' && now - c->since > LOGIN_TIMEOUT) {
            send_line(i, "ERR время ожидания входа истекло");
            c->closing = 1;
            c->since = now;
            flush_client(i);
        }
    }
}

static int create_listener(unsigned short port) {
    struct sockaddr_in addr;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;

    if (fd < 0) {
        perror("socket");
        return -1;
    }

    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
        perror("bind");
        close(fd);
        return -1;
    }
    if (listen(fd, SOMAXCONN) == -1) {
        perror("listen");
        close(fd);
        return -1;
    }

    set_nonblocking(fd);
    return fd;
}

int main(int argc, char **argv) {
    unsigned short port = DEFAULT_PORT;
    struct sigaction sa;
    int lfd;

    if (argc > 2) {
        fprintf(stderr, "Использование: %s [порт]\n", argv[0]);
        return 2;
    }
    if (argc == 2) {
        char *end;
        long v = strtol(argv[1], &end, 10);

        if (*argv[1] == '\0' || *end != '\0' || v < 1 || v > 65535) {
            fprintf(stderr, "Некорректный порт: %s\n", argv[1]);
            return 2;
        }
        port = (unsigned short)v;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;          
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    for (int i = 0; i < MAX_CLIENTS; i++)
        clients[i].fd = -1;

    lfd = create_listener(port);
    if (lfd < 0)
        return 1;

    log_line("сервер запущен, порт %u", port);

    while (!stop_flag) {
        struct pollfd fds[MAX_CLIENTS + 1];
        int owner[MAX_CLIENTS + 1];
        int nfds = 0;
        int rc;

        fds[nfds].fd = lfd;
        fds[nfds].events = POLLIN;
        owner[nfds++] = -1;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            client_t *c = &clients[i];

            if (c->fd < 0)
                continue;

            fds[nfds].fd = c->fd;
            fds[nfds].events = (short)((c->closing ? 0 : POLLIN) | (c->out_off < c->out_len ? POLLOUT : 0));
            owner[nfds++] = i;
        }

        rc = poll(fds, (nfds_t)nfds, 1000);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }

        for (int k = 0; k < nfds; k++) {
            int ci = owner[k];

            if (ci < 0) {
                if (fds[k].revents & POLLIN)
                    accept_clients(lfd);
                continue;
            }

            if (clients[ci].fd < 0 || clients[ci].dead)
                continue;

            if (fds[k].revents & POLLNVAL) {
                clients[ci].dead = 1;
                continue;
            }
            if (fds[k].revents & POLLOUT)
                flush_client(ci);
            if (!clients[ci].dead && (fds[k].revents & (POLLIN | POLLHUP | POLLERR))) {
                if (clients[ci].closing)
                    clients[ci].dead = 1;   
                else
                    handle_read(ci);
            }
        }

        housekeeping();
        sweep_dead();
    }

    log_line("остановка сервера (доставлено: личных %lu, групповых %lu)", stat_private, stat_group);

    for (int i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0) {
            send_line(i, "INFO сервер останавливается");
            close(clients[i].fd);
            free(clients[i].out);
            clients[i].fd = -1;
        }

    close(lfd);
    return 0;
}
