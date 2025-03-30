#ifndef PACKET_H
#define PACKET_H

#include <stdint.h>
#include <stddef.h>

// Reducimos el payload a 230 para que la estructura completa quepa en 240 bytes.
#define MAX_PAYLOAD_SIZE 230

#define PACKET_START 0x02
#define PACKET_END   0x03

// Estructura básica de tu protocolo
typedef struct {
    uint8_t  start;           // 0x02
    uint16_t packet_id;       // 2 bytes
    uint16_t total_packets;   // 2 bytes
    uint16_t payload_size;    // 2 bytes
    uint8_t  payload[MAX_PAYLOAD_SIZE]; // Hasta 230 bytes
    uint16_t checksum;        // 2 bytes (CRC-16 sobre el payload)
    uint8_t  end;             // 0x03
} Packet;

// Construye un paquete a partir de los datos.
void build_packet(Packet *pkt,
                  uint16_t packet_id,
                  uint16_t total_packets,
                  const uint8_t *data,
                  uint16_t data_len);

// Convierte la struct Packet a un bloque binario en out_buffer.
// Devuelve el número de bytes usados, o -1 si no cabe en out_buffer.
int serialize_packet(const Packet *pkt, uint8_t *out_buffer, size_t buffer_size);

// Toma un bloque binario en in_buffer y lo parsea a Packet, verificando CRC.
// Devuelve 0 si OK, o -1 si hay error (marcadores, CRC, etc.).
int parse_packet(const uint8_t *in_buffer, size_t in_size, Packet *out_pkt);

#endif // PACKET_H
