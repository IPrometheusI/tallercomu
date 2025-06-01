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
PI_SRC    := lora_test_pi.c crc16.c
UBT_SRC   := lora_test_ubuntu.c crc16.c

# Binarios
SRV_BIN   := server
CLI_BIN   := cliente
PI_BIN    := pi
UBT_BIN   := ubuntu

all: $(SRV_BIN) $(CLI_BIN) $(PI_BIN) $(UBT_BIN) 

# --- Servidor ---------------------------------------------------------
$(SRV_BIN): $(SRV_SRC) db.h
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

# --- Limpieza ---------------------------------------------------------
clean:
	rm -f $(SRV_BIN) $(CLI_BIN) $(UBT_BIN) $(PI_BIN) *.o

.PHONY: all clean
