# Makefile

CC = gcc
CFLAGS = -Wall

all: pi ubuntu

pi: lora_test_pi.c crc16.c
	$(CC) $(CFLAGS) -o pi lora_test_pi.c crc16.c

ubuntu: lora_test_ubuntu.c crc16.c
	$(CC) $(CFLAGS) -o ubuntu lora_test_ubuntu.c crc16.c

clean:
	rm -f pi ubuntu
