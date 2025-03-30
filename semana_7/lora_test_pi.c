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
#define MAX_PACKET_LEN 240
#define MAX_PAYLOAD    230

// Direcciones
static const int MY_ADDRESS   = 2; // Pi
static const int DEST_ADDRESS = 1; // Ubuntu

static int conexion_establecida = 0; // se setea cuando recibimos REQ_CONN y mandamos ACK

// ---------------------------------------------------------------------
// Configurar puerto serie
int configurar_puerto_serie(int fd, speed_t baud) {
    struct termios tty;
    memset(&tty, 0, sizeof(tty));

    if (tcgetattr(fd, &tty) != 0) {
        perror("Error al obtener config del puerto");
        return -1;
    }

    cfsetospeed(&tty, baud);
    cfsetispeed(&tty, baud);

    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;
    tty.c_cflag &= ~PARENB;
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CRTSCTS;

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
        usleep(100000);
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
// Construir paquete (igual que en Ubuntu)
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
    out_packet[1] = (uint8_t)(pkt_id & 0xFF);
    out_packet[2] = (uint8_t)((pkt_id >> 8) & 0xFF);
    out_packet[3] = (uint8_t)(total_pkts & 0xFF);
    out_packet[4] = (uint8_t)((total_pkts >> 8) & 0xFF);
    out_packet[5] = (uint8_t)(payload_len & 0xFF);
    out_packet[6] = (uint8_t)((payload_len >> 8) & 0xFF);

    memcpy(&out_packet[7], payload, payload_len);

    uint16_t crc = crc16(payload, payload_len);
    int pos_crc = 7 + payload_len;
    out_packet[pos_crc]   = (uint8_t)(crc & 0xFF);
    out_packet[pos_crc+1] = (uint8_t)((crc >> 8) & 0xFF);

    out_packet[pos_crc+2] = PACKET_END;
    *out_packet_len = pos_crc + 3;

    if (*out_packet_len > MAX_PACKET_LEN) {
        fprintf(stderr, "Excede tamaño de paquete.\n");
        return -1;
    }

    return 0;
}

// ---------------------------------------------------------------------
// Enviar fragmentado
int enviar_fragmentado(int fd, const uint8_t *data, size_t data_len) {
    uint16_t total_pkts = (uint16_t)(data_len / MAX_PAYLOAD);
    if (data_len % MAX_PAYLOAD != 0) {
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

        uint8_t packet_buf[256];
        uint16_t packet_len = 0;
        if (construir_paquete(pkt_id, total_pkts,
                              &data[offset],
                              (uint16_t)chunk_size,
                              packet_buf, &packet_len) < 0) {
            return -1;
        }

        // Enviar con AT+SEND
        char cmd[64];
        snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%d,",
                 DEST_ADDRESS, packet_len);

        if (enviar_comando_at(fd, cmd) < 0) {
            fprintf(stderr, "Error al mandar encabezado AT+SEND.\n");
            return -1;
        }

        int bytes_written = write(fd, packet_buf, packet_len);
        tcdrain(fd);
        if (bytes_written < 0) {
            perror("Error al escribir paquete");
            return -1;
        }

        printf("[TX] Paquete %u/%u (payload=%zu), total %d bytes.\n",
               pkt_id, total_pkts, chunk_size, packet_len);

        offset += chunk_size;
        pkt_id++;

        usleep(150000); // Pequeña pausa
    }

    return 0;
}

// ---------------------------------------------------------------------
// Parsear un paquete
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

    memcpy(out_payload, &buf[7], *out_payload_len);

    uint16_t crc_rx = buf[pos_crc] | (buf[pos_crc+1] << 8);
    uint16_t crc_calc = crc16(out_payload, *out_payload_len);
    if (crc_rx != crc_calc) return -1;

    return 0;
}

// ---------------------------------------------------------------------
// Leer no bloqueante y ver si llega REQ_CONN, mandar ACK_CONN,
// o si llegan paquetes
void leer_serial_no_bloqueante(int fd) {
    char buf[512];
    memset(buf, 0, sizeof(buf));

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);
    fcntl(fd, F_SETFL, flags);

    if (n <= 0) return;
    buf[n] = '\0';

    int direccion, length, val1, val2;
    char payload_ascii[512];

    if (sscanf(buf, "+RCV=%d,%d,%511[^,],%d,%d",
               &direccion, &length, payload_ascii, &val1, &val2) == 5)
    {
        // Si llega un REQ_CONN y no estábamos conectados
        if (!conexion_establecida && strcmp(payload_ascii, MSG_REQ_CONN) == 0) {
            conexion_establecida = 1;
            printf("Se recibió REQ_CONN, enviando ACK_CONN.\n");

            char cmd[128];
            snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                     DEST_ADDRESS, strlen(MSG_ACK_CONN), MSG_ACK_CONN);
            enviar_comando_at(fd, cmd);
            return;
        }

        // Asumimos que es un paquete binario
        if (length > 0 && length <= 240) {
            uint8_t packet_bin[240];
            memset(packet_bin, 0, sizeof(packet_bin));
            memcpy(packet_bin, payload_ascii, length);

            uint16_t pkt_id, total_pkts;
            uint8_t real_payload[256];
            uint16_t real_len;

            if (parsear_paquete(packet_bin, length,
                                &pkt_id, &total_pkts,
                                real_payload, &real_len) == 0) {
                printf("[RX] Paquete %u/%u (len=%u). CRC OK.\n",
                       pkt_id, total_pkts, real_len);
                printf("     Contenido: \"%.*s\"\n", real_len, (char*)real_payload);

                if (pkt_id == total_pkts) {
                    printf("     ** Último paquete **\n");
                }
            } else {
                printf("[RX] Paquete inválido o CRC erróneo.\n");
            }
        }
    }
}

// ---------------------------------------------------------------------
int main(int argc, char *argv[]) {
    const char *dev = "/dev/ttyUSB0";
    if (argc > 1) {
        dev = argv[1];
    }

    int fd = open(dev, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        perror("Error abriendo puerto");
        return 1;
    }

    if (configurar_puerto_serie(fd, B115200) < 0) {
        close(fd);
        return 1;
    }

    // Probar "AT"
    if (enviar_comando_at(fd, "AT") < 0) {
        printf("El módulo no responde.\n");
        close(fd);
        return 1;
    }
    printf("Módulo listo.\n");

    // Reset
    enviar_comando_at(fd, "AT+RESET");
    sleep(1);

    // Config
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "AT+ADDRESS=%d", MY_ADDRESS);
    enviar_comando_at(fd, tmp);

    enviar_comando_at(fd, "AT+NETWORKID=18");
    enviar_comando_at(fd, "AT+BAND=490000000");
    enviar_comando_at(fd, "AT+PARAMETER=9,7,1,12");
    enviar_comando_at(fd, "AT+CRFOP=22");

    printf("\nEsperando REQ_CONN...\n");

    // Bucle principal
    while (1) {
        leer_serial_no_bloqueante(fd);

        // Chequear si el usuario escribe algo
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 100000;

        int rv = select(STDIN_FILENO + 1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            char linea[512];
            memset(linea, 0, sizeof(linea));
            if (fgets(linea, sizeof(linea), stdin)) {
                size_t len = strlen(linea);
                if (len > 0 && linea[len - 1] == '\n') {
                    linea[len - 1] = '\0';
                }
                if (strcmp(linea, "exit") == 0) {
                    printf("Saliendo.\n");
                    break;
                }
                else if (strncmp(linea, "send ", 5) == 0) {
                    // Enviar fragmentado hacia Ubuntu
                    if (!conexion_establecida) {
                        printf("Aún no se recibió REQ_CONN (o no has iniciado handshake).\n");
                        continue;
                    }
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
