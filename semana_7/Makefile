# Makefile

CC = gcc
CFLAGS = -Wall

all: ubuntu pi

ubuntu: lora_test_pi.c crc16.c
	$(CC) $(CFLAGS) -o ubuntu lora_test_pi.c crc16.c

pi: lora_test_ubuntu.c crc16.c
	$(CC) $(CFLAGS) -o pi lora_test_ubuntu.c crc16.c

clean:
	rm -f ubuntu pi
