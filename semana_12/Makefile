# ---------------------------------
# Makefile para Server (AWS) y Cliente
# ---------------------------------

CC = gcc
CFLAGS = -Wall -Wextra -lpthread
MYSQL_CFLAGS = $(shell mysql_config --cflags)
MYSQL_LIBS = $(shell mysql_config --libs)

all: server cliente

server: server.c
	$(CC) $(CFLAGS) $(MYSQL_CFLAGS) server.c -o server $(MYSQL_LIBS)

cliente: cliente.c
	$(CC) $(CFLAGS) cliente.c -o cliente

clean:
	rm -f server cliente
