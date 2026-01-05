# ---------------------------------
# Makefile –Servidor, Cliente y capa MariaDB
# ---------------------------------

CC              := gcc
CFLAGS          := -Wall -Wextra -pthread
MYSQL_CFLAGS    := $(shell mysql_config --cflags)
MYSQL_LIBS      := $(shell mysql_config --libs)

# Fuentes
SRV_SRC   := server.c libs/db.c
CLI_SRC   := cliente.c
PI_SRC    := lora_pi.c libs/crc16.c
UBT_SRC   := lora_ubuntu.c libs/crc16.c
CEL_SRC   := lora_cel.c libs/crc16.c

# Binarios
SRV_BIN   := server
CLI_BIN   := cliente
PI_BIN    := pi
UBT_BIN   := ubuntu
CEL_BIN   := cel

all: $(SRV_BIN) $(CLI_BIN) $(PI_BIN) $(UBT_BIN) $(CEL_BIN)

# --- Servidor ---------------------------------------------------------
$(SRV_BIN): $(SRV_SRC) libs/db.h
	$(CC) $(CFLAGS) $(MYSQL_CFLAGS) $(SRV_SRC) -o $@ $(MYSQL_LIBS)

# --- Cliente ----------------------------------------------------------
$(CLI_BIN): $(CLI_SRC)
	$(CC) $(CFLAGS) $(CLI_SRC) -o $@
	
# --- Raspberry --------------------------------------------------------
$(PI_BIN): $(PI_SRC)
	$(CC) $(CLI_SRC) -o $@

# --- UBUNTU -----------------------------------------------------------
$(UBT_BIN): $(UBT_SRC)
	$(CC) $(UBT_SRC) -o $@

# --- Celular ----------------------------------------------------------
$(CEL_BIN): $(CEL_SRC)
	$(CC) $(CEL_SRC) -o $@

# --- Limpieza ---------------------------------------------------------
clean:
	rm -f $(SRV_BIN) $(CLI_BIN) $(UBT_BIN) $(PI_BIN) $(CEL_BIN) *.o

.PHONY: all clean
