#include "crc16.h"

#define CRC16_POLY 0x8005 // Polinomio utilizado para CRC-16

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
  uint16_t crc = 0xFFFF; // Valor inicial del CRC

  for (size_t i = 0; i < length; i++) {
    crc ^= data[i]; // XOR con el byte de datos

    for (int j = 0; j < 8; j++) { // Para cada bit del byte
      if (crc & 0x0001) {         // Si el bit más bajo es 1
        crc >>= 1;                // Desplazar CRC
        crc ^= CRC16_POLY;        // XOR con el polinomio
      } else {
        crc >>= 1; // Solo desplazar sin XOR
      }
    }
  }

  return crc; // Devuelve el CRC final
}
