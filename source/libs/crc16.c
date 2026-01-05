#include "crc16.h"

#define CRC16_POLY 0x8005

/*----------------------------
 * Function: crc16
 * ----------------------------
 * Calcula el CRC-16 de un bloque de datos usando el polinomio definido.
 *
 * Arguments:
 *	data: Buffer de entrada.
 *	length: Tamaño del buffer en bytes.
 *
 * Return:
 *	Valor CRC-16 calculado.
 */
uint16_t crc16(const uint8_t *data, size_t length) {
  uint16_t crc = 0xFFFF;

  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];

    for (int j = 0; j < 8; j++) {
      if (crc & 0x0001) {
        crc >>= 1;
        crc ^= CRC16_POLY;
      } else {
        crc >>= 1;
      }
    }
  }

  return crc;
}
