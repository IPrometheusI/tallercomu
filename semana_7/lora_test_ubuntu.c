#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <stdint.h>

#include "crc16.h"

// Mensajes de handshake
static const char *MSG_REQ_CONN = "REQ_CONN";
static const char *MSG_ACK_CONN = "ACK_CONN";

// Parámetros del protocolo de paquetes
#define PACKET_START   0x02
#define PACKET_END     0x03
#define MAX_PACKET_LEN 240   // Máx bytes totales por paquete
#define MAX_PAYLOAD    230   // 240 - 10 de cabecera (aprox)

// Direcciones
static const int MY_ADDRESS   = 1; // Ubuntu
static const int DEST_ADDRESS = 2; // Pi

// Variables globales
static int ack_conn = 0;    // Para saber si ya se recibió ACK del handshake
static int max_reintentos = 3;

// ---------------------------------------------------------------------
// Configurar puerto serie
int configurar_puerto_serie(int fd, speed_t baud) {
    struct termios tty;
    memset(&tty, 0, sizeof(tty));

    if (tcgetattr(fd, &tty) != 0) {
        perror("Error al obtener configuración del puerto");
        return -1;
    }

    cfsetospeed(&tty, baud);
    cfsetispeed(&tty, baud);

    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;       // 8 bits
    tty.c_cflag &= ~PARENB;   // Sin paridad
    tty.c_cflag &= ~CSTOPB;   // 1 bit de parada
    tty.c_cflag &= ~CRTSCTS;  // Sin flow control HW

    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_oflag &= ~OPOST;

    tty.c_cc[VMIN]  = 1;
    tty.c_cc[VTIME] = 0;

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        perror("Error al configurar el puerto");
        return -1;
    }
    return 0;
}

// ---------------------------------------------------------------------
// Enviar comando AT y esperar +OK / +ERROR
int enviar_comando_at(int fd, const char *cmd) {
    char buffer[256];
    char resp_buffer[256];

    snprintf(buffer, sizeof(buffer), "%s\r\n", cmd);

    tcflush(fd, TCIOFLUSH);

    int bytes_escritos = write(fd, buffer, strlen(buffer));
    if (bytes_escritos < 0) {
        perror("Error al escribir en el puerto");
        return -1;
    }
    tcdrain(fd);

    memset(resp_buffer, 0, sizeof(resp_buffer));
    int total_bytes = 0;
    int max_intentos = 10;

    for (int i = 0; i < max_intentos; i++) {
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        int n = read(fd, resp_buffer + total_bytes,
                     sizeof(resp_buffer) - total_bytes - 1);

        fcntl(fd, F_SETFL, flags);

        if (n > 0) {
            total_bytes += n;
            resp_buffer[total_bytes] = '\0';
            if (strstr(resp_buffer, "+OK") || strstr(resp_buffer, "+ERROR")) {
                break;
            }
        }
        usleep(100000); // 100 ms
    }

    if (total_bytes > 0) {
        if (strstr(resp_buffer, "+ERROR")) {
            return -1;
        }
        return 0;
    }

    return -1;
}

// ---------------------------------------------------------------------
// Construir un paquete con la estructura:
//  Byte0: PACKET_START (0x02)
//  Byte1..2 : pkt_id (2 bytes, LE)
//  Byte3..4 : total_pkts (2 bytes, LE)
//  Byte5..6 : payload_len (2 bytes, LE)
//  Byte7..(6+payload_len): payload
//  Byte(...+1..+2): CRC16 (2 bytes, LE)
//  Byte final: PACKET_END (0x03)
int construir_paquete(uint16_t pkt_id,
                      uint16_t total_pkts,
                      const uint8_t *payload,
                      uint16_t payload_len,
                      uint8_t *out_packet,
                      uint16_t *out_packet_len)
{
    if (payload_len > MAX_PAYLOAD) {
        fprintf(stderr, "Payload demasiado grande.\n");
        return -1;
    }

    out_packet[0] = PACKET_START;

    // ID
    out_packet[1] = (uint8_t)(pkt_id & 0xFF);
    out_packet[2] = (uint8_t)((pkt_id >> 8) & 0xFF);

    // total
    out_packet[3] = (uint8_t)(total_pkts & 0xFF);
    out_packet[4] = (uint8_t)((total_pkts >> 8) & 0xFF);

    // len
    out_packet[5] = (uint8_t)(payload_len & 0xFF);
    out_packet[6] = (uint8_t)((payload_len >> 8) & 0xFF);

    // copy payload
    memcpy(&out_packet[7], payload, payload_len);

    // CRC16
    uint16_t crc = crc16(payload, payload_len);
    int pos_crc = 7 + payload_len;
    out_packet[pos_crc]   = (uint8_t)(crc & 0xFF);
    out_packet[pos_crc+1] = (uint8_t)((crc >> 8) & 0xFF);

    // END
    out_packet[pos_crc+2] = PACKET_END;

    *out_packet_len = pos_crc + 3; // total size
    if (*out_packet_len > MAX_PACKET_LEN) {
        fprintf(stderr, "El paquete supera 240 bytes.\n");
        return -1;
    }

    return 0;
}

// ---------------------------------------------------------------------
// Enviar buffer grande en varios paquetes
int enviar_fragmentado(int fd, const uint8_t *data, size_t data_len) {
    // Calcular cuántos paquetes
    uint16_t total_pkts = (uint16_t)(data_len / MAX_PAYLOAD);
    if ((data_len % MAX_PAYLOAD) != 0) {
        total_pkts++;
    }
    if (total_pkts == 0) total_pkts = 1;

    printf("Enviando en %u paquetes...\n", total_pkts);

    uint16_t pkt_id = 1;
    size_t offset = 0;

    while (pkt_id <= total_pkts) {
        size_t chunk_size = data_len - offset;
        if (chunk_size > MAX_PAYLOAD) {
            chunk_size = MAX_PAYLOAD;
        }

        // Construir
        uint8_t packet_buf[256];
        uint16_t packet_len = 0;
        if (construir_paquete(pkt_id, total_pkts,
                              &data[offset],
                              (uint16_t)chunk_size,
                              packet_buf, &packet_len) < 0) {
            return -1;
        }

        // Enviar con "AT+SEND=dest,packet_len,"
        char cmd[64];
        snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%d,",
                 DEST_ADDRESS, packet_len);

        // 1) mandar el encabezado AT+SEND=...
        if (enviar_comando_at(fd, cmd) < 0) {
            fprintf(stderr, "Error al mandar encabezado AT+SEND.\n");
            return -1;
        }

        // 2) mandar el contenido binario
        int bytes_written = write(fd, packet_buf, packet_len);
        tcdrain(fd);

        if (bytes_written < 0) {
            perror("Error al escribir paquete");
            return -1;
        }

        printf("[TX] Paquete %u/%u (payload=%zu). Total %d bytes.\n",
               pkt_id, total_pkts, chunk_size, packet_len);

        offset += chunk_size;
        pkt_id++;

        // Pequeña pausa
        usleep(150000); // 150 ms
    }

    return 0;
}

// ---------------------------------------------------------------------
// Parsear un paquete recibido
int parsear_paquete(const uint8_t *buf, int len,
                    uint16_t *out_id,
                    uint16_t *out_total,
                    uint8_t *out_payload,
                    uint16_t *out_payload_len)
{
    if (len < 10) return -1;
    if (buf[0] != PACKET_START) return -1;
    if (buf[len-1] != PACKET_END) return -1;

    *out_id    = buf[1] | (buf[2] << 8);
    *out_total = buf[3] | (buf[4] << 8);
    *out_payload_len = buf[5] | (buf[6] << 8);

    if (*out_payload_len > MAX_PAYLOAD) return -1;

    int pos_crc = 7 + (*out_payload_len);
    if (pos_crc+2 > len-1) {
        return -1;
    }

    // Copiar payload
    memcpy(out_payload, &buf[7], *out_payload_len);

    // Revisar CRC
    uint16_t crc_rx = buf[pos_crc] | (buf[pos_crc+1] << 8);
    uint16_t crc_calc = crc16(out_payload, *out_payload_len);
    if (crc_rx != crc_calc) return -1;

    return 0;
}

// ---------------------------------------------------------------------
// Leer de forma no bloqueante para:
// - Detectar ACK_CONN (en handshake)
// - Recibir paquetes binarios del otro lado
static void leer_serial_no_bloqueante(int fd) {
    char buf[512];
    memset(buf, 0, sizeof(buf));

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);

    fcntl(fd, F_SETFL, flags);

    if (n <= 0) return;
    buf[n] = '\0';

    // Ejemplo: +RCV=2,10,<datos>,val1,val2
    int direccion, length, val1, val2;
    char payload_ascii[512];

    if (sscanf(buf, "+RCV=%d,%d,%511[^,],%d,%d",
               &direccion, &length, payload_ascii, &val1, &val2) == 5)
    {
        // Ver si es ACK_CONN
        if (strcmp(payload_ascii, MSG_ACK_CONN) == 0) {
            ack_conn = 1;
            return;
        }
        // Ver si es REQ_CONN (en caso de que la Pi inicie la conexión) - opcional
        // ... (no implementado aquí, pero podrías responder con un ACK_CONN)

        // Caso "normal": es un payload binario
        if (length > 0 && length <= 240) {
            uint8_t packet_bin[240];
            memset(packet_bin, 0, sizeof(packet_bin));
            memcpy(packet_bin, payload_ascii, length);

            // Parsear
            uint16_t pkt_id, total_pkts;
            uint8_t real_payload[256];
            uint16_t real_len = 0;

            if (parsear_paquete(packet_bin, length, &pkt_id, &total_pkts,
                                real_payload, &real_len) == 0) {
                printf("[RX] Paquete %u/%u (len=%u). CRC OK\n",
                       pkt_id, total_pkts, real_len);

                // Mostrar contenido como string (si es ASCII)
                printf("     Contenido: \"%.*s\"\n", real_len, (char*)real_payload);

                if (pkt_id == total_pkts) {
                    printf("     ** Último paquete de la tanda **\n");
                }
            } else {
                // Error de CRC o formato
                // Podrías pedir retransmisión, etc.
                printf("[RX] Error: Paquete inválido/CRC.\n");
            }
        }
    }
}

// ---------------------------------------------------------------------
// Handshake: envía REQ_CONN y espera ACK_CONN
int hacer_handshake_inicial(int fd) {
    ack_conn = 0;
    int intentos = 0;

    while (!ack_conn && intentos < max_reintentos) {
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                 DEST_ADDRESS, strlen(MSG_REQ_CONN), MSG_REQ_CONN);

        printf("Enviando REQ_CONN (intento %d)\n", intentos + 1);
        enviar_comando_at(fd, cmd);

        // Espera 1 segundo
        for (int i = 0; i < 10; i++) {
            leer_serial_no_bloqueante(fd);
            if (ack_conn) break;
            usleep(100000);
        }
        intentos++;
    }

    if (!ack_conn) {
        printf("No se recibió ACK_CONN.\n");
        return -1;
    }
    printf("Handshake OK.\n");
    return 0;
}

// ---------------------------------------------------------------------
int main(int argc, char *argv[]) {
    const char *dev = "/dev/ttyUSB0";
    if (argc > 1) {
        dev = argv[1];
    }

    int fd = open(dev, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        perror("Error abriendo puerto serie");
        return 1;
    }

    if (configurar_puerto_serie(fd, B115200) < 0) {
        close(fd);
        return 1;
    }

    // Chequeo con "AT"
    if (enviar_comando_at(fd, "AT") < 0) {
        printf("El módulo no responde.\n");
        close(fd);
        return 1;
    }
    printf("Módulo listo.\n");

    // Reset
    enviar_comando_at(fd, "AT+RESET");
    sleep(1);

    // Config inicial
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "AT+ADDRESS=%d", MY_ADDRESS);
    enviar_comando_at(fd, tmp);

    enviar_comando_at(fd, "AT+NETWORKID=18");
    enviar_comando_at(fd, "AT+BAND=490000000");
    enviar_comando_at(fd, "AT+PARAMETER=9,7,1,12");
    enviar_comando_at(fd, "AT+CRFOP=22");

    // Handshake
    if (hacer_handshake_inicial(fd) < 0) {
        close(fd);
        return 1;
    }

    // Bucle principal
    while (1) {
        // Leer datos entrantes
        leer_serial_no_bloqueante(fd);

        // Ver si usuario escribe algo en consola
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec  = 0;
        tv.tv_usec = 100000;  // 100 ms

        int rv = select(STDIN_FILENO + 1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            char linea[512];
            memset(linea, 0, sizeof(linea));
            if (fgets(linea, sizeof(linea), stdin)) {
                size_t len = strlen(linea);
                if (len > 0 && linea[len-1] == '\n') {
                    linea[len-1] = '\0';
                }
                if (strcmp(linea, "exit") == 0) {
                    printf("Saliendo.\n");
                    break;
                }
                else if (strncmp(linea, "send ", 5) == 0) {
                    // Enviar fragmentado
                    char *msg = linea + 5;
                    size_t msg_len = strlen(msg);
                    enviar_fragmentado(fd, (uint8_t*)msg, msg_len);
                }
            }
        }
    }

    close(fd);
    return 0;
}
