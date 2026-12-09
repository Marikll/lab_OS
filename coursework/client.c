#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <arpa/inet.h>

#define PORT 8080
#define BUFFER_SIZE 1024
#define MAX_NAME 32

int sock;

void *receive_messages(void *arg) {
    (void)arg;

    char buffer[BUFFER_SIZE];

    while (1) {
        ssize_t bytes = recv(sock, buffer, sizeof(buffer) - 1, 0);

        if (bytes <= 0) {
            printf("\nConnection closed by server.\n");
            break;
        }

        buffer[bytes] = '\0';
        printf("\n%s", buffer);
        printf("> ");
        fflush(stdout);
    }

    return NULL;
}

int main(void) {
    struct sockaddr_in server_address;
    char username[MAX_NAME];
    char message[BUFFER_SIZE];
    char response[BUFFER_SIZE];

    sock = socket(AF_INET, SOCK_STREAM, 0);

    if (sock == -1) {
        perror("socket");
        return 1;
    }

    memset(&server_address, 0, sizeof(server_address));

    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(PORT);

    if (inet_pton(AF_INET, "127.0.0.1",
                  &server_address.sin_addr) != 1) {
        perror("inet_pton");
        close(sock);
        return 1;
    }

    if (connect(sock, (struct sockaddr *)&server_address,
                sizeof(server_address)) == -1) {
        perror("connect");
        close(sock);
        return 1;
    }

    printf("Enter your username: ");

    if (fgets(username, sizeof(username), stdin) == NULL) {
        close(sock);
        return 1;
    }

    username[strcspn(username, "\n")] = '\0';

    if (strchr(username, ' ') != NULL ||
        strlen(username) == 0) {
        printf("Invalid username.\n");
        close(sock);
        return 1;
    }

    strcat(username, "\n");

    if (send(sock, username, strlen(username), 0) <= 0) {
        perror("send");
        close(sock);
        return 1;
    }

    ssize_t bytes = recv(sock, response, sizeof(response) - 1, 0);

    if (bytes <= 0) {
        printf("Server disconnected.\n");
        close(sock);
        return 1;
    }

    response[bytes] = '\0';

    if (strcmp(response, "LOGIN_OK\n") != 0) {
        printf("%s", response);
        close(sock);
        return 1;
    }

    printf("Connected successfully!\n");
    printf("To send a message: @username message\n");
    printf("To exit: /quit\n\n");

    pthread_t receiver;

    if (pthread_create(&receiver, NULL,
                       receive_messages, NULL) != 0) {
        perror("pthread_create");
        close(sock);
        return 1;
    }

    while (1) {
        printf("> ");
        fflush(stdout);

        if (fgets(message, sizeof(message), stdin) == NULL) {
            break;
        }

        message[strcspn(message, "\n")] = '\0';

        if (strcmp(message, "/quit") == 0) {
            send(sock, "QUIT\n", 5, 0);
            break;
        }

        printf("DEBUG: command = [%s]\n", message);
        if (message[0] == '@') {
            char *space = strchr(message, ' ');

            if (space == NULL || space == message + 1 ||
                space[1] == '\0') {
                printf("Format: @username message\n");
                continue;
            }

            *space = '\0';

            char command[BUFFER_SIZE];

            snprintf(command, sizeof(command), "MSG %s %s\n",
                    message + 1, space + 1);

            strcpy(message, command);

        } else if (strncmp(message, "/create ", 8) == 0) {

            char command[BUFFER_SIZE];
            snprintf(command, sizeof(command), "CREATE %s\n", message + 8);
            strcpy(message, command);
        } else if (strncmp(message, "/join ", 6) == 0) {

            char command[BUFFER_SIZE];
            snprintf(command, sizeof(command), "JOIN %s\n", message + 6);
            strcpy(message, command);
        } else if (strcmp(message, "/groups") == 0) {
    
            strcpy(message, "GROUPS\n");
        } else if (strncmp(message, "/group ", 7) == 0) {

            char *space = strchr(message + 7, ' ');

            if (space == NULL || space == message + 7 ||
                space[1] == '\0') {
                printf("Format: /group name message\n");
                continue;
            }
            *space = '\0';

            char command[BUFFER_SIZE];
            snprintf(command, sizeof(command), "GROUP %s %s\n", message + 7, space + 1);
            strcpy(message, command);

        } else {
            printf("Unknown command.\n");
            continue;
        }

        if (send(sock, message, strlen(message), 0) <= 0) {
            printf("Failed to send command.\n");
            break;
        }

    }

    shutdown(sock, SHUT_RDWR);
    close(sock);

    pthread_cancel(receiver);
    pthread_join(receiver, NULL);

    return 0;
}