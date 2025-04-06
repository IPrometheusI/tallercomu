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
// NUEVAS FUNCIONES AUXILIARES PARA MANEJO DE IMÁGENES
// ---------------------------------------------------------------------

/*
 * Muestra por pantalla los primeros `maxBytes` en formato hexadecimal 
 * para diagnosticar el contenido del buffer.
 */
static void imprimirBytesEnHex(const unsigned char *buffer, long tamano, int maxBytes) {
    long limite = (tamano < maxBytes) ? tamano : maxBytes;
    for (long i = 0; i < limite; i++) {
        printf("%02X ", buffer[i]);
    }
    if (tamano > maxBytes) {
        printf("... (y %ld bytes más)", tamano - maxBytes);
    }
    printf("\n");
}

/*
 * Lee un archivo binario (imagen u otro) desde disco y lo devuelve 
 * en un buffer dinámico. `*tamano` se llena con la cantidad de bytes leídos.
 * Debes liberar con `free()` el buffer una vez que no lo uses más.
 */
unsigned char *convertirImagenABuffer(const char *ruta, long *tamano) {
    printf("[convertirImagenABuffer] Abriendo archivo: %s\n", ruta);
    FILE *fp = fopen(ruta, "rb");
    if (!fp) {
        perror("[convertirImagenABuffer] Error abriendo la imagen");
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    rewind(fp);
    printf("[convertirImagenABuffer] Tamaño del archivo = %ld bytes\n", size);

    unsigned char *buffer = (unsigned char *)malloc(size);
    if (!buffer) {
        fprintf(stderr, "[convertirImagenABuffer] Sin memoria para %ld bytes\n", size);
        fclose(fp);
        return NULL;
    }

    size_t bytesLeidos = fread(buffer, 1, size, fp);
    fclose(fp);

    if (bytesLeidos < (size_t)size) {
        fprintf(stderr, "[convertirImagenABuffer] No se leyeron todos los bytes.\n");
        free(buffer);
        return NULL;
    }

    // Mostrar un vistazo en hex
    printf("[convertirImagenABuffer] Se leyeron %ld bytes (vista parcial):\n", size);
    imprimirBytesEnHex(buffer, size, 16);

    *tamano = size;
    return buffer;
}

/*
 * Crea un archivo local a partir de un buffer de datos crudos (imagen, etc.)
 * Luego (opcionalmente) podrías ejecutar un visor con "xdg-open".
 */
void mostrarImagenDesdeBuffer(const char *nombreSalida,
                              const unsigned char *buffer,
                              long tamano) {
    printf("[mostrarImagenDesdeBuffer] Guardando %ld bytes en '%s'\n", tamano, nombreSalida);
    FILE *fp = fopen(nombreSalida, "wb");
    if (!fp) {
        perror("Error creando archivo de salida");
        return;
    }
    size_t written = fwrite(buffer, 1, tamano, fp);
    fclose(fp);

    if (written < (size_t)tamano) {
        printf("No se escribieron todos los bytes en %s\n", nombreSalida);
        return;
    }
    printf("Archivo '%s' creado.\n", nombreSalida);

    // Descomenta si deseas abrir la imagen automáticamente (en Linux):
     char comando[256];
     snprintf(comando, sizeof(comando), "xdg-open %s", nombreSalida);
     system(comando);
}
// ---------------------------------------------------------------------


// ---------------------------------------------------------------------
// Funciones auxiliares para convertir binario <-> ASCII-HEX (originales)
// ---------------------------------------------------------------------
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

static const char *MSG_REQ_CONN = "REQ_CONN";
static const char *MSG_ACK_CONN = "ACK_CONN";

// Parámetros del protocolo
#define PACKET_START   0x02
#define PACKET_END     0x03
#define MAX_PACKET_LEN 240
#define MAX_PAYLOAD    100
#define BAR_LENGTH     40
#define MAX_ENTER      1024

// Aumentar si piensas enviar imágenes mayores a 2KB

#define MAX_CONC (5 * 1024 * 1024)  // 5 MiB = 5 * 1024 * 1024 = 5,242,880 bytes

// Bandera que indica si se debe salir del bucle debido a un disconnect del otro LoRA
static int should_exit = 0;


uint8_t tot_payload[MAX_CONC];
uint16_t payload_index = 0;

int ack_success = 0;
static const char *MSG_SUCCESS = "SUCCESS";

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
// Construir y parsear paquetes binarios (original)
// ---------------------------------------------------------------------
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

    uint16_t crc_rx = buf[pos_crc] | (buf[pos_crc+1] << 8);
    uint16_t crc_calc = crc16(out_payload, *out_payload_len);
    if (crc_rx != crc_calc) return -1;

    return 0;
}

// ---------------------------------------------------------------------
// Lectura no bloqueante del puerto para detectar ACK_CONN o paquetes
// ---------------------------------------------------------------------
static void leer_serial_no_bloqueante(int fd) {
    char buf[512];
    memset(buf, 0, sizeof(buf));
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);
    fcntl(fd, F_SETFL, flags);

    if (n <= 0) return;
    buf[n] = '\0';
    
    // +RCV=<dir>,<len>,<payload>,<val1>,<val2>
    int direccion, length, val1, val2;
    char payload_ascii[512];
    
    if ((sscanf(buf, "+RCV= %d, %d, %511[^,], %d, %d",
               &direccion, &length, payload_ascii, &val1, &val2) == 5) || 
        (sscanf(buf, "+OK\r\n+RCV= %d, %d, %511[^,], %d, %d",
               &direccion, &length, payload_ascii, &val1, &val2) == 5)) {
        
        if (strcmp(payload_ascii, MSG_SUCCESS) == 0) {
            ack_success = 1;
            return;
        }
        // ACK_CONN
        if (strcmp(payload_ascii, MSG_ACK_CONN) == 0) {
            ack_conn = 1;
            return;
        }        
        // Caso normal: datos en HEX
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
                printf("\r[RX] Paquete %u/%u payload_size = %u. CRC OK.\n", pid, tot, real_len);
                fflush(stdout);
                memcpy(tot_payload + payload_index, real_payload, real_len);
                payload_index += real_len;
                
                // Mandar confirmación de paquete
                char cmd[128];
                snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                         DEST_ADDRESS, strlen(MSG_SUCCESS), MSG_SUCCESS);
                enviar_comando_at(fd, cmd);
                
                // Mostrar barra de progreso
                if (pid <= tot){
                    int progress = pid * BAR_LENGTH / tot;
                    printf("\r[");
                    for (int j = 0; j < BAR_LENGTH; j++){
                        if (j < progress)
                            printf("#");
                        else
                            printf(" ");
                    }
                    printf("] %d%%", pid * 100 / tot);
                    fflush(stdout);
                }

                // Si es el último paquete, mostramos el contenido completo
                if (pid == tot) {
                    printf("\n     ** Último paquete de la tanda **\n");
                    printf("     Contenido total recibido (%d bytes).\n", payload_index);

                    // ------------------------------------------------------------------
                    // AQUÍ DETECTAMOS SI ES UN MENSAJE DE TEXTO O UNA IMAGEN
                    // Usa una cabecera tipo: "IMG_INCOMING <filename> <size>..."
                    // ------------------------------------------------------------------
                    tot_payload[payload_index] = '\0';  // Para tratarlo como string
                    // Por ejemplo, busca "IMG_INCOMING"
                    if (strncmp((char*)tot_payload, "IMG_INCOMING ", 13) == 0) {
                        // Formato esperado: "IMG_INCOMING <filename> <size>\n<...datos binarios...>"
                        char filename[128];
                        long sizeImg = 0;

                        // Extraer la primera línea
                        // Ej: "IMG_INCOMING foto.jpg 12345\n"
                        char *primera_linea = strtok((char*)tot_payload, "\n");
                        if (primera_linea) {
                            // parse:  IMG_INCOMING <filename> <size>
                            if (sscanf(primera_linea, "IMG_INCOMING %127s %ld", filename, &sizeImg) == 2) {
                                // Apuntar al resto de datos binarios
                                // `+1` al length de la primera línea + salto de línea
                                long cabecera_len = (long)strlen(primera_linea) + 1;
                                unsigned char *img_data = (unsigned char*)(tot_payload + cabecera_len);
                                long total_restante = payload_index - cabecera_len;

                                if (total_restante == sizeImg) {
                                    // Guardar a archivo y/o mostrar
                                    char salida[256];
                                    snprintf(salida, sizeof(salida), "recibida_%s", filename);
                                    mostrarImagenDesdeBuffer(salida, img_data, sizeImg);
                                } else {
                                    printf("La cantidad de bytes recibidos (%ld) no coincide con lo indicado (%ld)\n",
                                           total_restante, sizeImg);
                                }
                            }
                            else {
                                printf("Formato de cabecera IMG_INCOMING inválido.\n");
                            }
                        }
                    }

                    else {
                        // Texto normal:
                        if (strcmp((char*)tot_payload, "DISCONNECT") == 0) {
                            printf("Se recibió señal de desconexión remota.\n");
                            should_exit = 1;
                        } else {
                            printf("     Contenido: \"%.*s\"\n", payload_index, (char*)tot_payload);
                        }
                    }
                    payload_index = 0; // Reiniciar para la siguiente tanda

                }
            } else {
                printf("[RX] Paquete inválido o CRC erróneo.\n");
            }
        }
    }
}

// ---------------------------------------------------------------------
// Enviar en fragmentos binarios -> ASCII hex
// ---------------------------------------------------------------------
int enviar_fragmentado(int fd, const uint8_t *data, size_t data_len) {
    uint16_t total_pkts = (uint16_t)(data_len / MAX_PAYLOAD);
    if (data_len % MAX_PAYLOAD != 0) total_pkts++;
    if (total_pkts == 0) total_pkts = 1;

    printf("Enviando en %u paquetes...\n", total_pkts);

    uint16_t pkt_id = 1;
    size_t offset = 0;

    while (pkt_id <= total_pkts) {
        ack_success = 0;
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

        // Esperar el "SUCCESS" del receptor
        int counter = 0;
        while (ack_success == 0){
            leer_serial_no_bloqueante(fd);
            if (ack_success) {
                break;
            }
            else {
                counter += 1;
                usleep(200000);
                // Re-envío cada cierto tiempo
                if (!(counter % 30)) {
                    write(fd, full_cmd, strlen(full_cmd));
                    tcdrain(fd);
                }
            }
        }

        printf("\r[TX] Paquete %u/%u (payload_size = %zu bytes)\n",
               pkt_id, total_pkts, chunk_size);
        fflush(stdout);
        
        // Barra de progreso
        if (pkt_id <= total_pkts){
            int progress = pkt_id * BAR_LENGTH / total_pkts;
            printf("\r[");
            for (int j = 0; j < BAR_LENGTH; j++){
                if (j < progress)
                    printf("#");
                else
                    printf(" ");
            }
            printf("] %d%%", pkt_id * 100 / total_pkts);
            fflush(stdout);
        }

        offset += chunk_size;
        pkt_id++;
        usleep(200000);
    }
    printf("\nEnvío completado\n");
    return 0;
}

// ---------------------------------------------------------------------
// Enviar REQ_CONN y esperar ACK_CONN
// ---------------------------------------------------------------------
int hacer_handshake_inicial(int fd) {
    ack_conn = 0;
    int intentos = 0;

    while (!ack_conn && intentos < max_reintentos) {
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                 DEST_ADDRESS, strlen(MSG_REQ_CONN), MSG_REQ_CONN);

        printf("Enviando REQ_CONN (intento %d)\n", intentos + 1);
        enviar_comando_at(fd, cmd);

        // Espera 1 segundo, leyendo en cada iteración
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
// MAIN
// ---------------------------------------------------------------------
int main(int argc, char *argv[]) {
    const char *dev = "/dev/ttyUSB1";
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


        if (should_exit) {
        printf("Desconexión remota. Cerrando.\n");
        break;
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
                    // 1. Avisar a la otra parte que nos vamos
                    char *disconnect_msg = "DISCONNECT";
                    enviar_fragmentado(fd, (uint8_t*)disconnect_msg, strlen(disconnect_msg));

                    sleep(1); // <- le da tiempo al otro lora de recibirlo antes de cerrar

                    // 2. Mensaje local y salir
                    printf("Saliendo.\n");
                    break;
                }

                // --------------------------------------------------
                // Comando: "send <mensaje>"
                // --------------------------------------------------
                else if (strncmp(linea, "send ", 5) == 0) {
                    char *msg = linea + 5;
                    size_t msg_len = strlen(msg);
                    enviar_fragmentado(fd, (uint8_t*)msg, msg_len);
                }
                // --------------------------------------------------
                // Comando: "send_img <ruta_de_imagen>"
                // --------------------------------------------------
                else if (strncmp(linea, "send_img ", 9) == 0) {
                    char *ruta = linea + 9;
                    long tam = 0;
                    unsigned char *img_buf = convertirImagenABuffer(ruta, &tam);
                    if (!img_buf) {
                        printf("No se pudo leer la imagen.\n");
                        continue;
                    }
                    // Preparamos la cabecera: "IMG_INCOMING <filename> <size>\n"
                    // Supongamos que filename es simplemente el mismo que 'ruta'.
                    // (Podrías extraer solo el nombre sin ruta, etc.)
                    char cabecera[256];
                    snprintf(cabecera, sizeof(cabecera),
                             "IMG_INCOMING %s %ld\n", ruta, tam);

                    // Construimos el mensaje completo: [cabecera + datos imagen]
                    long totalSize = strlen(cabecera) + tam;
                    unsigned char *mensajeCompleto = malloc(totalSize);
                    if (!mensajeCompleto) {
                        printf("Error sin memoria.\n");
                        free(img_buf);
                        continue;
                    }

                    memcpy(mensajeCompleto, cabecera, strlen(cabecera));
                    memcpy(mensajeCompleto + strlen(cabecera), img_buf, tam);

                    printf("Enviando imagen '%s' de %ld bytes...\n", ruta, tam);
                    enviar_fragmentado(fd, mensajeCompleto, totalSize);

                    free(mensajeCompleto);
                    free(img_buf);
                }
            }
        }
    }

    close(fd);
    return 0;
}
