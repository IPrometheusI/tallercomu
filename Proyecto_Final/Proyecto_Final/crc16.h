#ifndef CRC16_H
#define CRC16_H

#include <stdint.h>
#include <stddef.h>

// Función que calcula el CRC-16 de un arreglo de bytes
uint16_t crc16(const uint8_t *data, size_t length);

#endif // CRC16_H
