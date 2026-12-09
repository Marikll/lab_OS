#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <stdbool.h>

#define PORT 8080
#define MAX_CLIENTS 100
#define MAX_NAME 32
#define BUFFER_SIZE 1024
#define MAX_GROUPS 50

typedef struct {
    int socket;
    char username[MAX_NAME];
    bool active;
} Client;

typedef struct {
    char name[MAX_NAME];
    bool active;
    bool members[MAX_CLIENTS];
} Group;

Group groups[MAX_GROUPS];
Client clients[MAX_CLIENTS];
pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;

int send_all(int socket, const char *message) {
    size_t total = strlen(message);
    size_t sent = 0;

    while (sent < total) {
        ssize_t n = send(socket, message + sent, total - sent, 0);
        if (n <= 0) {
            return -1;
        }
        sent += (size_t)n;
    }

    return 0;
}

int recv_line(int socket, char *buffer, size_t size) {
    size_t i = 0;

    while (i < size - 1) {
        char c;
        ssize_t n = recv(socket, &c, 1, 0);

        if (n <= 0) {
            return -1;
        }

        if (c == '\n') {
            break;
        }

        if (c != '\r') {
            buffer[i++] = c;
        }
    }

    buffer[i] = '\0';
    return (int)i;
}

void remove_client(int index) {
    pthread_mutex_lock(&clients_mutex);

    printf("User %s disconnected\n", clients[index].username);

    clients[index].active = false;
    clients[index].socket = -1;
    clients[index].username[0] = '\0';
    for (int i = 0; i < MAX_GROUPS; i++) {
        groups[i].members[index] = false;
    }
    pthread_mutex_unlock(&clients_mutex);
}


void handle_group_command(int socket, int client_index,
                          const char *username, char *buffer) {
    char *saveptr;
    char *command = strtok_r(buffer, " ", &saveptr);
    char *group_name = strtok_r(NULL, " ", &saveptr);

    if (command == NULL) {
        return;
    }

    if (strcmp(command, "GROUPS") == 0) {
        char result[BUFFER_SIZE] = "Available groups:\n";
        bool found = false;

        pthread_mutex_lock(&clients_mutex);

        for (int i = 0; i < MAX_GROUPS; i++) {
            if (groups[i].active) {
                size_t used = strlen(result);
                snprintf(result + used, sizeof(result) - used,
                         "%s\n", groups[i].name);
                found = true;
            }
        }

        pthread_mutex_unlock(&clients_mutex);

        if (!found) {
            strcat(result, "No groups yet.\n");
        }

        send_all(socket, result);
        return;
    }

    if (group_name == NULL ||
        strlen(group_name) >= MAX_NAME) {
        send_all(socket, "ERROR Invalid group name\n");
        return;
    }

    if (strcmp(command, "CREATE") == 0) {
        pthread_mutex_lock(&clients_mutex);

        int free_index = -1;
        bool exists = false;

        for (int i = 0; i < MAX_GROUPS; i++) {
            if (groups[i].active &&
                strcmp(groups[i].name, group_name) == 0) {
                exists = true;
                break;
            }

            if (!groups[i].active && free_index == -1) {
                free_index = i;
            }
        }

        if (exists) {
            pthread_mutex_unlock(&clients_mutex);
            send_all(socket, "ERROR Group already exists\n");
            return;
        }

        if (free_index == -1) {
            pthread_mutex_unlock(&clients_mutex);
            send_all(socket, "ERROR Group limit reached\n");
            return;
        }

        strcpy(groups[free_index].name, group_name);
        groups[free_index].active = true;
        groups[free_index].members[client_index] = true;

        pthread_mutex_unlock(&clients_mutex);

        char result[BUFFER_SIZE];
        snprintf(result, sizeof(result),
                 "Group %s created. You joined it.\n", group_name);
        send_all(socket, result);
        return;
    }

    if (strcmp(command, "JOIN") == 0) {
        pthread_mutex_lock(&clients_mutex);

        for (int i = 0; i < MAX_GROUPS; i++) {
            if (groups[i].active &&
                strcmp(groups[i].name, group_name) == 0) {

                groups[i].members[client_index] = true;

                pthread_mutex_unlock(&clients_mutex);

                send_all(socket, "You joined the group.\n");
                return;
            }
        }

        pthread_mutex_unlock(&clients_mutex);
        send_all(socket, "ERROR Group not found\n");
        return;
    }

    if (strcmp(command, "GROUP") == 0) {
        char *message = saveptr;

        if (message == NULL || *message == '\0') {
            send_all(socket, "ERROR Empty message\n");
            return;
        }

        char result[BUFFER_SIZE + MAX_NAME + 32];
        snprintf(result, sizeof(result),
                 "GROUP %s | %s: %s\n",
                 group_name, username, message);

        bool found = false;

        pthread_mutex_lock(&clients_mutex);

        for (int i = 0; i < MAX_GROUPS; i++) {
            if (groups[i].active &&
                strcmp(groups[i].name, group_name) == 0) {

                if (!groups[i].members[client_index]) {
                    pthread_mutex_unlock(&clients_mutex);
                    send_all(socket, "ERROR You are not in this group\n");
                    return;
                }

                for (int j = 0; j < MAX_CLIENTS; j++) {
                    if (groups[i].members[j] &&
                        clients[j].active) {
                        if (send_all(clients[j].socket, result) == 0) {
                            found = true;
                        }
                    }
                }

                break;
            }
        }

        pthread_mutex_unlock(&clients_mutex);

        if (!found) {
            send_all(socket, "ERROR Group not found or unavailable\n");
        }

        return;
    }

    send_all(socket, "ERROR Unknown command\n");
}

void *handle_client(void *arg) {
    int socket = *(int *)arg;
    free(arg);

    char buffer[BUFFER_SIZE];
    char username[MAX_NAME];

    // Получаем логин
    if (recv_line(socket, username, sizeof(username)) <= 0) {
        close(socket);
        return NULL;
    }

    if (strchr(username, ' ') != NULL ||
        strlen(username) >= MAX_NAME) {
        send_all(socket, "ERROR Invalid username\n");
        close(socket);
        return NULL;
    }

    int index = -1;

    pthread_mutex_lock(&clients_mutex);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active &&
            strcmp(clients[i].username, username) == 0) {
            index = -2;
            break;
        }

        if (!clients[i].active && index == -1) {
            index = i;
        }
    }

    if (index >= 0) {
        clients[index].socket = socket;
        strcpy(clients[index].username, username);
        clients[index].active = true;
    }

    pthread_mutex_unlock(&clients_mutex);

    if (index < 0) {
        send_all(socket, "ERROR Username unavailable\n");
        close(socket);
        return NULL;
    }

    printf("User %s connected\n", username);
    send_all(socket, "LOGIN_OK\n");

    // Обрабатываем сообщения
    while (recv_line(socket, buffer, sizeof(buffer)) > 0) {

        if (strcmp(buffer, "QUIT") == 0) {
            if (strncmp(buffer, "CREATE ", 7) == 0 ||
                strncmp(buffer, "JOIN ", 5) == 0 ||
                strncmp(buffer, "GROUP ", 6) == 0 ||
                strcmp(buffer, "GROUPS") == 0) {

                handle_group_command(socket, index, username, buffer);
                continue;
            }
        }

        if (strncmp(buffer, "MSG ", 4) == 0) {
            char *recipient = buffer + 4;
            char *message = strchr(recipient, ' ');

            if (message == NULL) {
                send_all(socket, "ERROR Invalid message\n");
                continue;
            }

            *message = '\0';
            message++;

            char result[BUFFER_SIZE + MAX_NAME + 32];

            snprintf(result, sizeof(result),
                     "PRIVATE %s: %s\n", username, message);

            bool found = false;

            pthread_mutex_lock(&clients_mutex);

            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (clients[i].active &&
                    strcmp(clients[i].username, recipient) == 0) {

                    if (send_all(clients[i].socket, result) == 0) {
                        found = true;
                    }
                    break;
                }
            }

            pthread_mutex_unlock(&clients_mutex);

            if (found) {
                send_all(socket, "MESSAGE_SENT\n");
            } else {
                send_all(socket, "ERROR User not found\n");
            }
        }
    }

    remove_client(index);
    close(socket);

    return NULL;
}

int main(void) {
    int server_socket;
    struct sockaddr_in address;

    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].active = false;
        clients[i].socket = -1;
    }

    server_socket = socket(AF_INET, SOCK_STREAM, 0);

    if (server_socket == -1) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR,
               &opt, sizeof(opt));

    memset(&address, 0, sizeof(address));

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    if (bind(server_socket, (struct sockaddr *)&address,
             sizeof(address)) == -1) {
        perror("bind");
        close(server_socket);
        return 1;
    }

    if (listen(server_socket, 10) == -1) {
        perror("listen");
        close(server_socket);
        return 1;
    }

    printf("Server started on port %d\n", PORT);

    while (1) {
        int *client_socket = malloc(sizeof(int));

        if (client_socket == NULL) {
            perror("malloc");
            continue;
        }

        *client_socket = accept(server_socket, NULL, NULL);

        if (*client_socket == -1) {
            perror("accept");
            free(client_socket);
            continue;
        }

        pthread_t thread;

        if (pthread_create(&thread, NULL,
                           handle_client, client_socket) != 0) {
            perror("pthread_create");
            close(*client_socket);
            free(client_socket);
            continue;
        }

        pthread_detach(thread);
    }

    close(server_socket);
    pthread_mutex_destroy(&clients_mutex);

    return 0;
}