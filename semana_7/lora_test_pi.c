/**********************************************************
 * lora_test_pi.c
 *  - Usa Packet (máx 230 payload) + CRC16 + HEX decoding
 *  - Raspberry Pi side (ADDRESS=2)
 **********************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>

#include "packet.h"
#include "utils.h"

static const char *MSG_REQ_CONN = "REQ_CONN";
static const char *MSG_ACK_CONN = "ACK_CONN";

static const int MY_ADDRESS     = 2;
static const int DEST_ADDRESS   = 1;

static int conexion_establecida = 0;

// Para reconstruir archivos grandes:
static uint8_t g_file_buffer[1024 * 1024]; // 1 MB
static size_t  g_file_offset  = 0;
static uint16_t g_total_packets_expected = 0;
static uint16_t g_packets_received = 0;

// --------------------------------------------------------------------------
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

// --------------------------------------------------------------------------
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
    int max_intentos_lectura = 10;

    for (int i = 0; i < max_intentos_lectura; i++) {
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

// --------------------------------------------------------------------------
// Una vez parseado un Packet OK, lo agregamos a g_file_buffer y cuando sea
// el último (ID=total_packets), lo guardamos a 'recibido.bin'.
static void procesar_paquete(const Packet *pkt) {
    if (pkt->packet_id == 1) {
        // Es el primer paquete de la nueva transferencia
        g_file_offset = 0;
        g_total_packets_expected = pkt->total_packets;
        g_packets_received = 0;
        memset(g_file_buffer, 0, sizeof(g_file_buffer));
        printf("[RX] Nuevo archivo => total_packets=%d\n", pkt->total_packets);
    }

    // Insertar payload
    if (g_file_offset + pkt->payload_size <= sizeof(g_file_buffer)) {
        memcpy(g_file_buffer + g_file_offset, pkt->payload, pkt->payload_size);
        g_file_offset += pkt->payload_size;
        g_packets_received++;
    } else {
        printf("[RX] Error: buffer overflow, archivo demasiado grande.\n");
        return;
    }

    // Si es el último paquete, guardamos a disco
    if (pkt->packet_id == pkt->total_packets) {
        printf("[RX] Último paquete %d/%d. Guardando a 'recibido.bin'...\n",
               pkt->packet_id, pkt->total_packets);
        if (write_buffer_to_file("recibido.bin", g_file_buffer, g_file_offset) == 0) {
            printf("[RX] Archivo 'recibido.bin' guardado (%zu bytes)\n", g_file_offset);
        } else {
            printf("[RX] Error al escribir 'recibido.bin'\n");
        }
    } else {
        printf("[RX] Paquete %d/%d OK, offset=%zu\n",
               pkt->packet_id, pkt->total_packets, g_file_offset);
    }
}

// --------------------------------------------------------------------------
static void procesar_paquete_binario(const uint8_t *raw, size_t raw_len) {
    Packet pkt;
    if (parse_packet(raw, raw_len, &pkt) == 0) {
        procesar_paquete(&pkt);
    } else {
        printf("[RX] Error: paquete inválido (CRC o formato)\n");
    }
}

// --------------------------------------------------------------------------
// Maneja una línea de "+RCV=" para ver si es REQ_CONN/ACK_CONN o un block hex
void manejar_renglon_rcv(const char *line, int fd) {
    // +RCV=<dir>,<len>,<data>...
    int direccion = 0;
    int longitud  = 0;
    if (sscanf(line, "+RCV=%d,%d,", &direccion, &longitud) != 2) {
        return;
    }

    // Ubicar donde empieza la data
    const char *p = strchr(line, ','); // 1a coma
    if (!p) return;
    p = strchr(p+1, ','); // 2a coma
    if (!p) return;
    p++; // data

    char temp[2048];
    if (longitud >= (int)sizeof(temp)) {
        printf("[RX] Error: longitud muy grande.\n");
        return;
    }
    memcpy(temp, p, longitud);
    temp[longitud] = '\0';

    // Detectar REQ_CONN
    if (strcmp(temp, MSG_REQ_CONN) == 0) {
        if (!conexion_establecida) {
            conexion_establecida = 1;
            printf("[RX] Llego REQ_CONN, enviando ACK_CONN...\n");
            char cmd[300];
            snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                     DEST_ADDRESS, strlen(MSG_ACK_CONN), MSG_ACK_CONN);
            enviar_comando_at(fd, cmd);
        }
        return;
    }
    // Detectar ACK_CONN
    if (strcmp(temp, MSG_ACK_CONN) == 0) {
        conexion_establecida = 1;
        printf("[RX] Llego ACK_CONN\n");
        return;
    }

    // Caso contrario, asumimos 'temp' es un string hex
    static uint8_t bin_buf[1024];
    int bin_len = hex_to_bin(temp, bin_buf, sizeof(bin_buf));
    if (bin_len < 0) {
        printf("[RX] Error al decodificar hex.\n");
        return;
    }

    // Parseamos
    procesar_paquete_binario(bin_buf, bin_len);
}

// --------------------------------------------------------------------------
void leer_serial_no_bloqueante(int fd) {
    char buf[1024];
    memset(buf, 0, sizeof(buf));

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);
    fcntl(fd, F_SETFL, flags);

    if (n > 0) {
        buf[n] = '\0';
        // Dividir en líneas
        char *saveptr = NULL;
        char *line = strtok_r(buf, "\r\n", &saveptr);
        while (line) {
            if (strstr(line, "+RCV=")) {
                manejar_renglon_rcv(line, fd);
            }
            line = strtok_r(NULL, "\r\n", &saveptr);
        }
    }
}

// --------------------------------------------------------------------------
int main(int argc, char *argv[]) {
    const char *dispositivo_serie = "/dev/ttyUSB0";
    if (argc > 1) {
        dispositivo_serie = argv[1];
    }

    int fd = open(dispositivo_serie, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        perror("Error al abrir el puerto serie");
        return 1;
    }

    if (configurar_puerto_serie(fd, B115200) < 0) {
        close(fd);
        return 1;
    }

    // "AT"
    if (enviar_comando_at(fd, "AT") < 0) {
        printf("No responde AT.\n");
        close(fd);
        return 1;
    }
    printf("Módulo en Raspberry Pi listo (ADDRESS=2).\n");

    // Reset
    enviar_comando_at(fd, "AT+RESET");
    sleep(1);

    // Config
    enviar_comando_at(fd, "AT+ADDRESS=2");
    enviar_comando_at(fd, "AT+NETWORKID=18");
    enviar_comando_at(fd, "AT+BAND=490000000");
    enviar_comando_at(fd, "AT+PARAMETER=9,7,1,12");
    enviar_comando_at(fd, "AT+CRFOP=22");

    printf("Esperando REQ_CONN...\n");

    while (1) {
        leer_serial_no_bloqueante(fd);

        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        struct timeval tv = {0, 100000}; // 100ms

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
                    printf("Saliendo...\n");
                    break;
                }
                else if (strncmp(linea, "send ", 5) == 0) {
                    // Enviar un texto en ASCII normal
                    const char *msg = linea + 5;
                    char cmd[300];
                    snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                             DEST_ADDRESS, strlen(msg), msg);
                    enviar_comando_at(fd, cmd);
                    printf("[TX] => %s\n", msg);
                }
                else {
                    printf("Comandos:\n");
                    printf("  send <texto> -> Envía <texto> ASCII\n");
                    printf("  exit -> Salir\n");
                }
            }
        }
    }

    close(fd);
    return 0;
}
