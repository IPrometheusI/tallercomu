# ------------------------------------------------------
# Makefile para compilar:
#   - lora_test_ubuntu (usa crc16.o, packet.o, utils.o, lora_test_ubuntu.o)
#   - lora_test_pi     (usa crc16.o, packet.o, utils.o, lora_test_pi.o)
# ------------------------------------------------------

CC     = gcc
CFLAGS = -Wall -Wextra -O2

# Fuentes comunes
OBJS_COMMON = crc16.o packet.o utils.o

# Fuentes específicas
OBJS_UBUNTU = lora_test_ubuntu.o
OBJS_PI     = lora_test_pi.o

# "all" construye ambos ejecutables
all: lora_test_ubuntu lora_test_pi

# Ejecutable lora_test_ubuntu
lora_test_ubuntu: $(OBJS_COMMON) $(OBJS_UBUNTU)
	$(CC) $(CFLAGS) -o $@ $^

# Ejecutable lora_test_pi
lora_test_pi: $(OBJS_COMMON) $(OBJS_PI)
	$(CC) $(CFLAGS) -o $@ $^

# Regla genérica para compilar cualquier .c a .o
%.o: %.c
	$(CC) $(CFLAGS) -c $<

# "clean" elimina archivos intermedios y ejecutables
clean:
	rm -f *.o lora_test_ubuntu lora_test_pi
