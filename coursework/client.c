#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <time.h>
#include <unistd.h>

#include "protocol.h"

#define IN_SIZE 4096                    /* буфер строки, вводимой пользователем */

typedef enum { 
    ST_NEED_LOGIN, 
    ST_LOGIN_SENT, 
    ST_READY 
} state_t;

static int     sock = -1;
static state_t state = ST_NEED_LOGIN;
static int     quitting = 0;
static int     tty = 0;

static const char *prompt(void) {
    return state == ST_NEED_LOGIN ? "Логин: " : "> ";
}

static void show_prompt(void) {
    if (tty && !quitting && state != ST_LOGIN_SENT) {
        fputs(prompt(), stdout);
        fflush(stdout);
    }
}

static void show(const char *fmt, ...){
    va_list ap;

    if (tty)
        fputs("\r\033[K", stdout);

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);

    putchar('\n');
    show_prompt();
    fflush(stdout);
}

static int send_all(const char *data, size_t len) {
    while (len > 0) {
        ssize_t n = send(sock, data, len, MSG_NOSIGNAL);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        data += n;
        len -= (size_t)n;
    }
    return 0;
}

static int send_cmd(const char *fmt, ...) {
    char buf[MAX_LINE + 2];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, MAX_LINE, fmt, ap);
    va_end(ap);

    if (n < 0 || n >= MAX_LINE)
        return -1;

    buf[n++] = '\n';
    return send_all(buf, (size_t)n);
}

static void print_help(void) {
    puts("Команды:");
    puts("  /msg <логин> <текст>     личное сообщение");
    puts("  /create <группа>         создать группу");
    puts("  /join <группа>           вступить в группу");
    puts("  /leave <группа>          выйти из группы");
    puts("  /g <группа> <текст>      сообщение в группу");
    puts("  /users                   кто в сети");
    puts("  /groups                  список групп");
    puts("  /members <группа>        участники группы");
    puts("  /help                    эта справка");
    puts("  /quit                    выход (или Ctrl+D)");
}

static char *skip_spaces(char *p) {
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

static void do_quit(void) {
    if (!quitting) {
        quitting = 1;
        send_cmd("QUIT");
    }
}

static int handle_user_line(char *line){
    char *p = line;

    if (state == ST_NEED_LOGIN) {
        char *login = next_word(&p);

        if (login == NULL || *skip_spaces(p) != '\0' || !valid_name(login, MAX_LOGIN)) {
            show("Логин: 1-%d символов из A-Z a-z 0-9 _ -", MAX_LOGIN);
            return 0;
        }
        state = ST_LOGIN_SENT;
        return send_cmd("LOGIN %s", login);
    }

    if (*skip_spaces(line) == '\0')
        return 0;

    if (line[0] != '/') {
        show("Это не команда. Сообщения отправляются так: /msg <логин> <текст> или /g <группа> <текст>. /help - справка");
        return 0;
    }

    {
        char *cmd = next_word(&p);

        if (strcmp(cmd, "/help") == 0) {
            print_help();
            show_prompt();
        } else if (strcmp(cmd, "/quit") == 0) {
            do_quit();
        } else if (strcmp(cmd, "/users") == 0) {
            return send_cmd("USERS");
        } else if (strcmp(cmd, "/groups") == 0) {
            return send_cmd("GROUPS");
        } else if (strcmp(cmd, "/members") == 0 || strcmp(cmd, "/create") == 0 ||
                   strcmp(cmd, "/join") == 0 || strcmp(cmd, "/leave") == 0) {
            char *name = next_word(&p);
            const char *proto = strcmp(cmd, "/members") == 0 ? "MEMBERS" :
                                strcmp(cmd, "/create") == 0  ? "GCREATE" :
                                strcmp(cmd, "/join") == 0    ? "GJOIN" : "GLEAVE";

            if (name == NULL || *skip_spaces(p) != '\0' || !valid_name(name, MAX_GROUP)) {
                show("Формат: %s <группа> (1-%d символов из A-Z a-z 0-9 _ -)", cmd, MAX_GROUP);
                return 0;
            }
            return send_cmd("%s %s", proto, name);
        } else if (strcmp(cmd, "/msg") == 0 || strcmp(cmd, "/g") == 0) {
            char *to = next_word(&p);
            char *text = skip_spaces(p);
            int group = strcmp(cmd, "/g") == 0;

            if (to == NULL || *text == '\0' || !valid_name(to, MAX_LOGIN)) {
                show("Формат: %s <%s> <текст>", cmd, group ? "группа" : "логин");
                return 0;
            }
            if (strlen(text) > MAX_TEXT) {
                show("Сообщение длиннее %d байт, не отправлено", MAX_TEXT);
                return 0;
            }
            if (send_cmd("%s %s %s", group ? "GMSG" : "MSG", to, text) == -1)
                return -1;
            show("(вы -> %s%s) %s", group ? "группа " : "", to, text);
        } else {
            show("Неизвестная команда %s. /help - справка", cmd);
        }
    }
    return 0;
}

static void handle_server_line(char *line) {
    char *p = line;
    char *cmd = next_word(&p);
    char *rest = skip_spaces(p);

    if (cmd == NULL)
        return;

    if (strcmp(cmd, "OK") == 0) {
        if (state == ST_LOGIN_SENT) {
            state = ST_READY;
            show("[сервер] %s", rest);
            show("Введите /help для списка команд");
        } else {
            show("[сервер] %s", rest);
        }
    } else if (strcmp(cmd, "ERR") == 0) {
        if (state == ST_LOGIN_SENT)
            state = ST_NEED_LOGIN;
        show("[ошибка] %s", rest);
    } else if (strcmp(cmd, "INFO") == 0) {
        show("* %s", rest);
    } else if (strcmp(cmd, "MSG") == 0) {
        char *from = next_word(&p);
        show("[личное] %s: %s", from ? from : "?", skip_spaces(p));
    } else if (strcmp(cmd, "GMSG") == 0) {
        char *group = next_word(&p);
        char *from = next_word(&p);
        show("[%s] %s: %s", group ? group : "?", from ? from : "?", skip_spaces(p));
    } else if (strcmp(cmd, "USERS") == 0) {
        show("Онлайн:%s", *rest ? "" : " никого");
        if (*rest)
            show("  %s", rest);
    } else if (strcmp(cmd, "GROUPS") == 0) {
        show("Группы:%s", *rest ? "" : " нет");
        if (*rest)
            show("  %s", rest);
    } else if (strcmp(cmd, "MEMBERS") == 0) {
        char *group = next_word(&p);
        show("Участники %s: %s", group ? group : "?", skip_spaces(p));
    } else {
        show("[?] %s", line);
    }
}

static int connect_to(const char *host, const char *port) {
    struct addrinfo hints, *res, *ai;
    int fd = -1;
    int rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;          
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, port, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        return -1;
    }

    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);

    if (fd < 0)
        perror("connect");
    return fd;
}

static char ubuf[IN_SIZE];           
static size_t ulen = 0;
static int discard = 0;        

static int process_ubuf(void) {
    size_t start = 0;

    while (!quitting && state != ST_LOGIN_SENT) {
        char *nl = memchr(ubuf + start, '\n', ulen - start);

        if (nl == NULL)
            break;

        *nl = '\0';
        if (nl > ubuf + start && nl[-1] == '\r')
            nl[-1] = '\0';

        if (discard)
            discard = 0;              
        else if (handle_user_line(ubuf + start) == -1)
            return -1;

        start = (size_t)(nl - ubuf) + 1;
    }

    ulen -= start;
    memmove(ubuf, ubuf + start, ulen);

    if (ulen >= IN_SIZE - 1) {        
        show("Строка слишком длинная, пропущена");
        ulen = 0;
        discard = 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *host = "127.0.0.1";
    const char *port = "5555";
    char sbuf[MAX_SRV_LINE + 1];       
    size_t slen = 0;
    int stdin_open = 1;
    time_t quit_at = 0;
    int one = 1;

    if (argc > 3) {
        fprintf(stderr, "Использование: %s [хост [порт]]\n", argv[0]);
        return 2;
    }
    if (argc >= 2)
        host = argv[1];
    if (argc == 3)
        port = argv[2];

    signal(SIGPIPE, SIG_IGN);
    tty = isatty(STDIN_FILENO);

    sock = connect_to(host, port);
    if (sock < 0)
        return 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    printf("Подключено к %s:%s\n", host, port);
    show_prompt();
    fflush(stdout);

    for (;;) {
        struct pollfd fds[2];
        int nfds = 0, sock_idx, in_idx = -1;

        fds[nfds].fd = sock;
        fds[nfds].events = POLLIN;
        sock_idx = nfds++;

        if (stdin_open && !quitting && state != ST_LOGIN_SENT) {
            fds[nfds].fd = STDIN_FILENO;
            fds[nfds].events = POLLIN;
            in_idx = nfds++;
        }

        if (poll(fds, (nfds_t)nfds, 500) < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            return 1;
        }

        if (quitting && quit_at == 0)
            quit_at = time(NULL);
        if (quitting && time(NULL) - quit_at > 3)
            return 0;

        if (fds[sock_idx].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = recv(sock, sbuf + slen, MAX_SRV_LINE - slen, 0);
            size_t start = 0;

            if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) {
                if (!quitting)
                    show("Соединение с сервером закрыто");
                return quitting ? 0 : 1;
            }
            if (n > 0) {
                slen += (size_t)n;
                for (;;) {
                    char *nl = memchr(sbuf + start, '\n', slen - start);

                    if (nl == NULL)
                        break;
                    *nl = '\0';
                    handle_server_line(sbuf + start);
                    start = (size_t)(nl - sbuf) + 1;
                }
                slen -= start;
                memmove(sbuf, sbuf + start, slen);

                if (slen >= MAX_SRV_LINE) {
                    fprintf(stderr, "Ошибка протокола: слишком длинная строка от сервера\n");
                    return 1;
                }
            }
        }

        if (in_idx >= 0 && (fds[in_idx].revents & (POLLIN | POLLHUP))) {
            ssize_t n = read(STDIN_FILENO, ubuf + ulen, IN_SIZE - 1 - ulen);

            if (n == 0)
                stdin_open = 0;               
            else if (n > 0)
                ulen += (size_t)n;
            else if (errno != EINTR && errno != EAGAIN) {
                perror("read");
                return 1;
            }
        }

        if (process_ubuf() == -1) {
            fprintf(stderr, "Ошибка отправки\n");
            return 1;
        }

        if (!stdin_open && !quitting && state != ST_LOGIN_SENT) {
            if (ulen > 0 && !discard) {
                ubuf[ulen++] = '\n';
                if (process_ubuf() == -1) {
                    fprintf(stderr, "Ошибка отправки\n");
                    return 1;
                }
            }
            ulen = 0;
            discard = 0;
            if (!quitting && state != ST_LOGIN_SENT)
                do_quit();
        }
    }
}
