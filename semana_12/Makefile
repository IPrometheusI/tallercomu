# ---------------------------------
# Makefile para Chat y MariaDB Server
# ---------------------------------

CC = gcc
CFLAGS = -Wall -Wextra -lpthread
MYSQL_CFLAGS = $(shell mysql_config --cflags)
MYSQL_LIBS = $(shell mysql_config --libs)

all: server_mariadb cliente_mariadb

server_mariadb: server_mariadb.c
	$(CC) $(CFLAGS) $(MYSQL_CFLAGS) server_mariadb.c -o server_mariadb $(MYSQL_LIBS)

cliente_mariadb: cliente_mariadb.c
	$(CC) $(CFLAGS) cliente_mariadb.c -o cliente_mariadb

clean:
	rm -f server_mariadb cliente_mariadb
