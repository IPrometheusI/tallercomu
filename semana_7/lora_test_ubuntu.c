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

// ---------------------------------------------------------------------
// Funciones auxiliares para convertir binario <-> ASCII-HEX
static void hex_encode(const uint8_t *in, size_t in_len, char *out) {
    static const char *hex_digits = "0123456789ABCDEF";
    for (size_t i = 0; i < in_len; i++) {
        uint8_t b = in[i];
        out[i*2]   = hex_digits[(b >> 4) & 0x0F];
        out[i*2+1] = hex_digits[b & 0x0F];
    }
    out[in_len*2] = '\0';
}

static int hex_decode(const char *in, size_t in_len, uint8_t *out) {
    if (in_len % 2 != 0) {
        return -1;
    }
    int out_len = (int)(in_len / 2);

    for (int i = 0; i < out_len; i++) {
        char c1 = in[i*2];
        char c2 = in[i*2 + 1];
        uint8_t nib1, nib2;

        if (c1 >= '0' && c1 <= '9')      nib1 = c1 - '0';
        else if (c1 >= 'A' && c1 <= 'F') nib1 = c1 - 'A' + 10;
        else if (c1 >= 'a' && c1 <= 'f') nib1 = c1 - 'a' + 10;
        else return -1;

        if (c2 >= '0' && c2 <= '9')      nib2 = c2 - '0';
        else if (c2 >= 'A' && c2 <= 'F') nib2 = c2 - 'A' + 10;
        else if (c2 >= 'a' && c2 <= 'f') nib2 = c2 - 'a' + 10;
        else return -1;

        out[i] = (nib1 << 4) | nib2;
    }

    return out_len;
}
// ---------------------------------------------------------------------

// Mensajes de handshake
static const char *MSG_REQ_CONN = "REQ_CONN";
static const char *MSG_ACK_CONN = "ACK_CONN";


// Parámetros del protocolo
#define PACKET_START   0x02
#define PACKET_END     0x03
#define MAX_PACKET_LEN 240
#define MAX_PAYLOAD    100
#define BAR_LENGTH     40
#define MAX_ENTER      1024


// Concatenacion del mensaje
#define MAX_CONC 2048
uint8_t tot_payload[MAX_CONC];
uint16_t payload_index = 0;


// Paquetes perdidos
int lost_pkts[10] = {};
static const char *MSG_SEND_AGAIN = "SEND_AGAIN";
int send_again = 0;
char *last_msg;

static const int MY_ADDRESS   = 1; // Ubuntu
static const int DEST_ADDRESS = 2; // Pi

static int ack_conn = 0;
static int max_reintentos = 3;

// ---------------------------------------------------------------------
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



int esperar_respuesta_tx(int fd, char *out_buffer, int bufsize) {
    char resp[256];
    memset(resp, 0, sizeof(resp));

    for (int i = 0; i < 50; i++) {
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        int n = read(fd, resp, sizeof(resp) - 1);
        fcntl(fd, F_SETFL, flags);

        if (n > 0) {
            resp[n] = '\0';
            if (out_buffer) {
                strncpy(out_buffer, resp, bufsize - 1);
                out_buffer[bufsize - 1] = '\0';
            }
            return 0;
        }
        usleep(100000); // Esperar 100ms
    }

    return -1; // Timeout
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
// Construir paquete binario
int construir_paquete(uint16_t pkt_id,
                      uint16_t total_pkts,
                      const uint8_t *payload,
                      uint16_t payload_len,
                      uint8_t *out_packet,
                      uint16_t *out_packet_len)
{
    if (payload_len > MAX_PAYLOAD) {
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
        return -1;
    }

    return 0;
}

// ---------------------------------------------------------------------
// Enviar fragmentado (en binario), pero convertido a ASCII-hex
int enviar_fragmentado(int fd, const uint8_t *data, size_t data_len) {
    uint16_t total_pkts = (uint16_t)(data_len / MAX_PAYLOAD);
    if (data_len % MAX_PAYLOAD != 0) total_pkts++;
    if (total_pkts == 0) total_pkts = 1;

    printf("Enviando en %u paquetes...\n", total_pkts);

    uint16_t pkt_id = 1;
    size_t offset = 0;

    while (pkt_id <= total_pkts) {
        size_t chunk_size = data_len - offset;
        if (chunk_size > MAX_PAYLOAD) chunk_size = MAX_PAYLOAD;

        uint8_t packet_bin[256];
        uint16_t packet_len = 0;

        if (construir_paquete(pkt_id, total_pkts,
                              &data[offset],
                              (uint16_t)chunk_size,
                              packet_bin, &packet_len) < 0) {
            fprintf(stderr, "Error construyendo paquete.\n");
            return -1;
        }

        char hex_str[512];
        hex_encode(packet_bin, packet_len, hex_str);
        int hex_len = (int)strlen(hex_str);

        char full_cmd[600];
        snprintf(full_cmd, sizeof(full_cmd),
                 "AT+SEND=%d,%d,%s\r\n", DEST_ADDRESS, hex_len, hex_str);

        int bytes_written = write(fd, full_cmd, strlen(full_cmd));
        tcdrain(fd);
        if (bytes_written < 0) {
            perror("Error al escribir full_cmd");
            return -1;
        }

        // Esperar confirmación del módulo
        char resp_buf[256];
        if (esperar_respuesta_tx(fd, resp_buf, sizeof(resp_buf)) < 0) {
            fprintf(stderr, "No se recibió respuesta del módulo tras enviar paquete %u\n", pkt_id);
            return -1;
        } else {
            //printf(">> RCV respuesta módulo: %s\n", resp_buf);
            if (strstr(resp_buf, "+ERR=17")) {
                fprintf(stderr, "El módulo aún no terminó la TX anterior (ERR=17). Esperando más tiempo...\n");
                usleep(300000); // Esperar 300ms adicionales
            }
        }

        printf("\r[TX] Paquete %u/%u (payload_size = %zu bytes)                         \n",
               pkt_id, total_pkts, chunk_size);
        fflush(stdout);
        
        if (pkt_id <= total_pkts){
            int progress = pkt_id*BAR_LENGTH/total_pkts;
            
            printf("\r[");
            for (int j = 0; j < BAR_LENGTH; j++){
                if (j < progress)
                    printf("#");
                else
                    printf(" ");
            }
            printf("] %d%%", pkt_id*100/total_pkts);
            fflush(stdout);
        }

        offset += chunk_size;
        pkt_id++;

        usleep(100000); // Pausa entre paquetes
    }
    printf("\nEnvío completado\n");
    return 0;
}


// ---------------------------------------------------------------------
// Parsear paquete binario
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
    if (pos_crc+2 > len-1) return -1;

    memcpy(out_payload, &buf[7], *out_payload_len);

    // Revisar CRC
    uint16_t crc_rx = buf[pos_crc] | (buf[pos_crc+1] << 8);
    uint16_t crc_calc = crc16(out_payload, *out_payload_len);
    if (crc_rx != crc_calc) return -1;

    return 0;
}

// ---------------------------------------------------------------------
// Leer de forma no bloqueante y detectar ACK_CONN o paquetes
static void leer_serial_no_bloqueante(int fd) {
    char buf[512];
    memset(buf, 0, sizeof(buf));

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);
    fcntl(fd, F_SETFL, flags);

    if (n <= 0) return;
    buf[n] = '\0';
    //printf(">> RCV bruto: %s\n", buf);


    // +RCV=<dir>,<len>,<payload>,<val1>,<val2>
    int direccion, length, val1, val2;
    char payload_ascii[512];

    if (sscanf(buf, "+RCV=%d,%d,%511[^,],%d,%d",
               &direccion, &length, payload_ascii, &val1, &val2) == 5)
    {
        // ¿Es ACK_CONN?
        if (strcmp(payload_ascii, MSG_ACK_CONN) == 0) {
            ack_conn = 1;
            return;
        }
        
        if (strcmp(payload_ascii, MSG_SEND_AGAIN) == 0) {
            send_again = 1;
            return;
        }
        
        // ¿Es REQ_CONN (por si la Pi iniciara)?
        // No implementamos en este lado la respuesta, pero se podría...

        // Sino, asumimos que es un string HEX con 'length' caracteres
        if (length > 0 && length <= 480) { // 240 bin -> 480 hex
            uint8_t packet_bin[240];
            memset(packet_bin, 0, sizeof(packet_bin));

            // decodificar hex
            int decoded_len = hex_decode(payload_ascii, length, packet_bin);
            if (decoded_len < 0) {
                printf("[RX] Error decodificando HEX.\n");
                return;
            }

            // parsear el paquete binario
            uint16_t pid, tot;
            uint8_t real_payload[256];
            uint16_t real_len = 0;
            
            if (parsear_paquete(packet_bin, decoded_len,
                                &pid, &tot, real_payload, &real_len) == 0) {
                printf("\r[RX] Paquete %u/%u payload_size = %u. CRC OK.                 \n", pid, tot, real_len);
                fflush(stdout);
                //printf("     Contenido: \"%.*s\"\n", real_len, (char*)real_payload);
                
                memcpy(tot_payload + payload_index, real_payload, real_len);
                payload_index += real_len;
                
                //Paquetes perdidos
                lost_pkts[pid -1] = 1;
                
                if (pid <= tot){
                    int progress = pid*BAR_LENGTH/tot;
                    
                    printf("\r[");
                    for (int j = 0; j < BAR_LENGTH; j++){
                        if (j < progress)
                            printf("#");
                        else
                            printf(" ");
                    }
                    printf("] %d%%", pid*100/tot);
                    fflush(stdout);
                }

                if (pid == tot) {
                    printf("\n     ** Último paquete de la tanda **\n");
                    printf("     Contenido: \"%.*s\"\n", payload_index, (char*)tot_payload);
                    for (int h = 0; h<tot; h++){
                        if (!lost_pkts[h]){
                            printf("\n------Hubo perdida de paquetes------\n");
                            printf("\n--------Realizando solicitud--------\n");
                            char cmd[128];
                            snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                                      DEST_ADDRESS, strlen(MSG_SEND_AGAIN), MSG_SEND_AGAIN);
                            enviar_comando_at(fd, cmd);
                            break;
                        }
                        lost_pkts[h] = 0;
                    }
                    payload_index = 0;
                }
            } else {
                printf("[RX] Paquete inválido o CRC erróneo.\n");
            }
        }
    }
}

// ---------------------------------------------------------------------
// Enviar REQ_CONN y esperar ACK_CONN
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

    // Test AT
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

    // Handshake
    if (hacer_handshake_inicial(fd) < 0) {
        close(fd);
        return 1;
    }
    
    // Bucle principal
    while (1) {
        leer_serial_no_bloqueante(fd);
        
        if (send_again){
            printf("\n------Solicitud de reenvío------\n");
            size_t last_msg_len = strlen(last_msg);
            enviar_fragmentado(fd, (uint8_t*)last_msg, last_msg_len);
            send_again = 0;
        
        }
        // Leer std input
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 100000;

        int rv = select(STDIN_FILENO + 1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            char linea[MAX_ENTER];
            memset(linea, 0, sizeof(linea));
            if (fgets(linea, sizeof(linea), stdin)) {
                size_t len = strlen(linea);
                if (len > 0 && linea[len - 1] == '\n') {
                    linea[len - 1] = '\0';
                }

                if (strcmp(linea, "exit") == 0) {
                    printf("Saliendo.\n");
                    break;
                } else if (strncmp(linea, "send ", 5) == 0) {
                    // Enviar fragmentado
                    char *msg = linea + 5;
                    last_msg = msg;
                    size_t msg_len = strlen(msg);
                    enviar_fragmentado(fd, (uint8_t*)msg, msg_len);
                }
            }
        }
    }

    close(fd);
    return 0;
}
