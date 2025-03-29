#include <stdio.h>
#include "crc16.h"

int main() {
    const uint8_t data[] = "HELLO";  // Datos para probar la biblioteca
    size_t length = sizeof(data) - 1;

    uint16_t crc = crc16(data, length);

    printf("CRC-16 calculado para 'HELLO': 0x%04X\n", crc);

    return 0;
}
