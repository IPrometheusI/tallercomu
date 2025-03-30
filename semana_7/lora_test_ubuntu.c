/**********************************************************
 * lora_test_ubuntu.c
 *  - Usa Packet (máx 230 payload) + CRC16 + HEX encoding
 *  - Ubuntu side (ADDRESS=1)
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

// Asumimos que la Pi tiene ADDRESS=2
static const int DEST_ADDRESS = 2;

static int ack_conn = 0;
static int max_reintentos = 3;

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
void leer_serial_no_bloqueante(int fd) {
    char buf[512];
    memset(buf, 0, sizeof(buf));

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);

    fcntl(fd, F_SETFL, flags);

    if (n > 0) {
        buf[n] = '\0';
        // Si en la respuesta viene MSG_ACK_CONN
        if (strstr(buf, MSG_ACK_CONN)) {
            ack_conn = 1;
            printf("[RX] Recibido ACK_CONN\n");
        }
    }
}

// --------------------------------------------------------------------------
int hacer_handshake_inicial(int fd) {
    int intentos = 0;
    while (!ack_conn && intentos < max_reintentos) {
        // Enviar MSG_REQ_CONN en ASCII
        char cmd[300];
        snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                 DEST_ADDRESS, strlen(MSG_REQ_CONN), MSG_REQ_CONN);

        printf("-> Enviando REQ_CONN (intento %d)\n", intentos+1);
        enviar_comando_at(fd, cmd);

        // Espera ~1 segundo
        for (int i = 0; i < 10; i++) {
            leer_serial_no_bloqueante(fd);
            if (ack_conn) break;
            usleep(100000);
        }
        intentos++;
    }

    if (!ack_conn) {
        printf("No se pudo establecer conexión (no llegó ACK_CONN)\n");
        return -1;
    }
    printf("Handshake completado: conexión establecida.\n");
    return 0;
}

// --------------------------------------------------------------------------
// Envía un bloque binario "data" en 1 o más paquetes (230 bytes de payload máx),
// codificados en hex.
static void enviar_binario_en_paquetes(int fd, const uint8_t *data, size_t data_len) {
    if (!data || data_len == 0) {
        printf("No hay datos para enviar.\n");
        return;
    }

    // Calcular total de paquetes
    uint16_t total_packets = (data_len + MAX_PAYLOAD_SIZE - 1) / MAX_PAYLOAD_SIZE;

    size_t offset = 0;
    for (uint16_t pkt_id = 1; pkt_id <= total_packets; pkt_id++) {
        size_t chunk_size = data_len - offset;
        if (chunk_size > MAX_PAYLOAD_SIZE) {
            chunk_size = MAX_PAYLOAD_SIZE;
        }

        Packet pkt;
        build_packet(&pkt, pkt_id, total_packets,
                     data + offset, (uint16_t)chunk_size);

        // Serializar (bin)
        uint8_t bin_buf[1 + 2 + 2 + 2 + MAX_PAYLOAD_SIZE + 2 + 1];
        int bin_len = serialize_packet(&pkt, bin_buf, sizeof(bin_buf));
        if (bin_len < 0) {
            printf("Error al serializar el paquete.\n");
            return;
        }

        // Convertir bin -> hex
        char hex_buf[2 * sizeof(bin_buf) + 1];
        bin_to_hex(bin_buf, bin_len, hex_buf);
        int hex_len = strlen(hex_buf);

        // Enviar con AT+SEND en ASCII
        char cmd_prefix[64];
        snprintf(cmd_prefix, sizeof(cmd_prefix), "AT+SEND=%d,%d,",
                 DEST_ADDRESS, hex_len);

        // 1) Enviar "AT+SEND=2,<hex_len>,"
        enviar_comando_at(fd, cmd_prefix);
        // 2) Enviar la cadena hex + \r\n
        tcflush(fd, TCIOFLUSH);
        write(fd, hex_buf, hex_len);
        write(fd, "\r\n", 2);
        tcdrain(fd);

        printf("[TX] Paquete %d/%d, payload=%zu bytes (hex=%d chars)\n",
               pkt_id, total_packets, chunk_size, hex_len);

        offset += chunk_size;
        usleep(300000);
    }

    printf("Se enviaron %zu bytes en %d paquete(s).\n", data_len, total_packets);
}

// --------------------------------------------------------------------------
static void enviar_texto_en_paquetes(int fd, const char *texto) {
    size_t len = strlen(texto);
    if (len == 0) {
        printf("Texto vacío.\n");
        return;
    }
    enviar_binario_en_paquetes(fd, (const uint8_t*)texto, len);
}

// --------------------------------------------------------------------------
// Envía un archivo binario (imagen, etc.) a través de LoRa en múltiples paquetes.
static void enviar_imagen(int fd, const char *filename) {
    size_t file_size = 0;
    uint8_t *file_data = read_file_to_buffer(filename, &file_size);
    if (!file_data) {
        printf("No se pudo leer el archivo '%s'\n", filename);
        return;
    }

    printf("Leídos %zu bytes del archivo '%s'. Enviando...\n", file_size, filename);
    enviar_binario_en_paquetes(fd, file_data, file_size);
    free(file_data);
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

    // Verificar "AT"
    if (enviar_comando_at(fd, "AT") < 0) {
        printf("No responde AT. Revisa conexiones.\n");
        close(fd);
        return 1;
    }
    printf("Módulo listo en Ubuntu (ADDRESS=1).\n");

    // Reset
    enviar_comando_at(fd, "AT+RESET");
    sleep(1);

    // Config
    enviar_comando_at(fd, "AT+ADDRESS=1");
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
                    const char *texto = linea + 5;
                    enviar_texto_en_paquetes(fd, texto);
                }
                else if (strncmp(linea, "imgsend ", 8) == 0) {
                    const char *filename = linea + 8;
                    enviar_imagen(fd, filename);
                }
                else {
                    printf("Comandos disponibles:\n");
                    printf("  send <texto>    - Envía <texto> en paquetes (hex)\n");
                    printf("  imgsend <ruta>  - Envía un archivo binario (ej. imagen)\n");
                    printf("  exit            - Salir\n");
                }
            }
        }
    }

    close(fd);
    return 0;
}
