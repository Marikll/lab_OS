CC     = gcc
CFLAGS = -Wall -Wextra -O2

all: server client

server: server.c protocol.h
	$(CC) $(CFLAGS) -o $@ server.c

client: client.c protocol.h
	$(CC) $(CFLAGS) -o $@ client.c

# Сборка с санитайзерами для проверки утечек и неопределённого поведения
asan:
	$(CC) -Wall -Wextra -g -O1 -fsanitize=address,undefined -o server_asan server.c
	$(CC) -Wall -Wextra -g -O1 -fsanitize=address,undefined -o client_asan client.c

test: all
	python3 tests/test_server.py

clean:
	rm -f server client server_asan client_asan
