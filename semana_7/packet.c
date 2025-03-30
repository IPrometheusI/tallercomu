#include "packet.h"
#include "crc16.h"
#include <string.h>

// Construye un Packet a partir de datos
void build_packet(Packet *pkt,
                  uint16_t packet_id,
                  uint16_t total_packets,
                  const uint8_t *data,
                  uint16_t data_len)
{
    pkt->start = PACKET_START;
    pkt->end   = PACKET_END;

    pkt->packet_id     = packet_id;
    pkt->total_packets = total_packets;

    // Asegurarnos de no exceder el tamaño máximo (230).
    if (data_len > MAX_PAYLOAD_SIZE) {
        data_len = MAX_PAYLOAD_SIZE;
    }
    pkt->payload_size = data_len;

    memset(pkt->payload, 0, MAX_PAYLOAD_SIZE);
    memcpy(pkt->payload, data, data_len);

    // Calcular CRC-16 sobre payload
    uint16_t crc = crc16(pkt->payload, data_len);
    pkt->checksum = crc;
}

int serialize_packet(const Packet *pkt, uint8_t *out_buffer, size_t buffer_size)
{
    // Tamaño mínimo requerido:
    //  start(1) + ID(2) + total(2) + size(2) + payload(...) + crc(2) + end(1)
    size_t needed = 1 + 2 + 2 + 2 + pkt->payload_size + 2 + 1;
    if (needed > buffer_size) {
        return -1;
    }

    size_t offset = 0;

    // 1) start
    out_buffer[offset++] = pkt->start;

    // 2) packet_id (2 bytes)
    memcpy(&out_buffer[offset], &pkt->packet_id, 2);
    offset += 2;

    // 3) total_packets (2 bytes)
    memcpy(&out_buffer[offset], &pkt->total_packets, 2);
    offset += 2;

    // 4) payload_size (2 bytes)
    memcpy(&out_buffer[offset], &pkt->payload_size, 2);
    offset += 2;

    // 5) payload
    memcpy(&out_buffer[offset], pkt->payload, pkt->payload_size);
    offset += pkt->payload_size;

    // 6) checksum
    memcpy(&out_buffer[offset], &pkt->checksum, 2);
    offset += 2;

    // 7) end
    out_buffer[offset++] = pkt->end;

    return offset; // bytes usados
}

int parse_packet(const uint8_t *in_buffer, size_t in_size, Packet *out_pkt)
{
    // Tamaño mínimo (sin payload) = 10 bytes
    if (in_size < 10) {
        return -1;
    }

    size_t offset = 0;
    out_pkt->start = in_buffer[offset++];
    if (out_pkt->start != PACKET_START) {
        return -1;
    }

    memcpy(&out_pkt->packet_id, &in_buffer[offset], 2);
    offset += 2;

    memcpy(&out_pkt->total_packets, &in_buffer[offset], 2);
    offset += 2;

    memcpy(&out_pkt->payload_size, &in_buffer[offset], 2);
    offset += 2;

    if (out_pkt->payload_size > MAX_PAYLOAD_SIZE) {
        return -1;
    }
    if (offset + out_pkt->payload_size + 2 + 1 > in_size) {
        return -1;
    }

    memset(out_pkt->payload, 0, MAX_PAYLOAD_SIZE);
    memcpy(out_pkt->payload, &in_buffer[offset], out_pkt->payload_size);
    offset += out_pkt->payload_size;

    memcpy(&out_pkt->checksum, &in_buffer[offset], 2);
    offset += 2;

    out_pkt->end = in_buffer[offset++];
    if (out_pkt->end != PACKET_END) {
        return -1;
    }

    // Verificar CRC
    uint16_t calc_crc = crc16(out_pkt->payload, out_pkt->payload_size);
    if (calc_crc != out_pkt->checksum) {
        return -1; // CRC no coincide
    }

    return 0; // OK
}
