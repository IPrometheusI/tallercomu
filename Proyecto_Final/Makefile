# ---------------------------------
# Makefile –Servidor, Cliente y capa MariaDB
# ---------------------------------

CC              := gcc
CFLAGS          := -Wall -Wextra -pthread
MYSQL_CFLAGS    := $(shell mysql_config --cflags)
MYSQL_LIBS      := $(shell mysql_config --libs)

# Fuentes
SRV_SRC   := server.c db.c
CLI_SRC   := cliente.c

# Binarios
SRV_BIN   := server
CLI_BIN   := cliente

all: $(SRV_BIN) $(CLI_BIN)

# --- Servidor ---------------------------------------------------------
$(SRV_BIN): $(SRV_SRC) db.h
	$(CC) $(CFLAGS) $(MYSQL_CFLAGS) $(SRV_SRC) -o $@ $(MYSQL_LIBS)

# --- Cliente ----------------------------------------------------------
$(CLI_BIN): $(CLI_SRC)
	$(CC) $(CFLAGS) $(CLI_SRC) -o $@

# --- Limpieza ---------------------------------------------------------
clean:
	rm -f $(SRV_BIN) $(CLI_BIN) *.o

.PHONY: all clean
