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

#include <arpa/inet.h>
#include <ctype.h>

#include "crc16.h"


// ---------------------------------------------------------------------
// Constantes para sockets
// ---------------------------------------------------------------------

#define SERVER_IP       "0.0.0.0"  // Escuchar en todas las interfaces
#define PORT            8080
#define BUFFER_SIZE     4096
#define MAX_CLIENTES    10         // Máximo de clientes simultáneos
int cel_fd;
int rasp_fd;
int pc_fd;


/* Estructura para manejar clientes en hilos */
typedef struct {
    int client_fd;
    struct sockaddr_in client_addr;
} client_info_t;


// ---------------------------------------------------------------------
// NUEVAS FUNCIONES AUXILIARES PARA MANEJO DE IMÁGENES
// ---------------------------------------------------------------------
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

    printf("[convertirImagenABuffer] Se leyeron %ld bytes (vista parcial):\n", size);
    imprimirBytesEnHex(buffer, size, 16);

    *tamano = size;
    return buffer;
}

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

    // En Raspbian podrías instalar un visor y abrirlo, por ejemplo:
     char comando[256];
     snprintf(comando, sizeof(comando), "xdg-open %s", nombreSalida);
     system(comando);
}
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

static const char *MSG_REQ_CONN = "REQ_CONN";
static const char *MSG_ACK_CONN = "ACK_CONN";
static const char *MSG_FAIL_COMM = "FAIL_COMM"; //Para fallo de reenvio de paquetes


#define PACKET_START   0x02
#define PACKET_END     0x03
#define MAX_PACKET_LEN 240
#define MAX_PAYLOAD    100
#define BAR_LENGTH     40
#define MAX_ENTER      1024


#define MAX_CONC (5 * 1024 * 1024)  // 5 MiB = 5 * 1024 * 1024 = 5,242,880 bytes

// Bandera que indica si se debe salir del bucle debido a un disconnect del otro LoRA
static int should_exit = 0;

uint8_t tot_payload[MAX_CONC];
uint16_t payload_index = 0;

int ack_success = 0;
static const char *MSG_SUCCESS = "SUCCESS";
int last_pkt = 0;

static const int MY_ADDRESS   = 2; // Pi
static const int DEST_ADDRESS = 1; // Ubuntu

static int conexion_establecida = 0;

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
// Leer de forma no bloqueante y reconstruir tot_payload
// ---------------------------------------------------------------------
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
    
    //printf("recibido: %s\n", buf);
    
    if (sscanf(buf, "+OK\r\n+RCV=%d,%d,%511[^,],%d,%d", &direccion, &length, payload_ascii, &val1, &val2) == 5 ||
        sscanf(buf, "+RCV=%d,%d,%511[^,],%d,%d", &direccion, &length, payload_ascii, &val1, &val2) == 5)
    {
        if (!conexion_establecida && strcmp(payload_ascii, MSG_REQ_CONN) == 0) {
            conexion_establecida = 1;
            printf("Se recibió REQ_CONN, enviando ACK_CONN.\n");

            char cmd[128];
            snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s", DEST_ADDRESS, strlen(MSG_ACK_CONN), MSG_ACK_CONN);
            enviar_comando_at(fd, cmd);
            return;
        }

        if (strcmp(payload_ascii, MSG_SUCCESS) == 0) {
            ack_success = 1;
            return;
        }

        if (length > 0 && length <= 480) {
            uint8_t packet_bin[240];
            memset(packet_bin, 0, sizeof(packet_bin));

            int decoded_len = hex_decode(payload_ascii, length, packet_bin);
            if (decoded_len < 0) {
                printf("[RX] Error decodificando HEX.\n");
                return;
            }

            uint16_t pid, tot;
            uint8_t real_payload[256];
            uint16_t real_len = 0;

            if (parsear_paquete(packet_bin, decoded_len, &pid, &tot, real_payload, &real_len) == 0) {
                if (pid == 1) {
                    payload_index = 0;
                    memset(tot_payload, 0, sizeof(tot_payload));
                    last_pkt = 0;
                }

                if (pid != last_pkt) {
                    printf("\r[RX] Paquete %u/%u (payload_size=%u bytes). CRC=OK.\n", pid, tot, real_len);
                    fflush(stdout);

                    memcpy(tot_payload + payload_index, real_payload, real_len);
                    payload_index += real_len;
                    last_pkt = pid;
                }

                char cmd[128];
                snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s", DEST_ADDRESS, strlen(MSG_SUCCESS), MSG_SUCCESS);
                enviar_comando_at(fd, cmd);

                if (pid <= tot){
                    int progress = pid * BAR_LENGTH / tot;
                    printf("\r[");
                    for (int j = 0; j < BAR_LENGTH; j++)
                        printf(j < progress ? "#" : " ");
                    printf("] %d%%", pid * 100 / tot);
                    fflush(stdout);
                }

                if (pid == tot) {
                    printf("\n     ** Último paquete **\n");
                    printf("     Se han acumulado %d bytes.\n", payload_index);

                    tot_payload[payload_index] = '\0';
                    if (strncmp((char*)tot_payload, "IMG_INCOMING ", 13) == 0) {
                        char filename[128];
                        long sizeImg = 0;
                        char *primera_linea = strtok((char*)tot_payload, "\n");
                        if (primera_linea &&
                            sscanf(primera_linea, "IMG_INCOMING %127s %ld", filename, &sizeImg) == 2) {
                            long hdr_len = strlen(primera_linea) + 1;
                            unsigned char *img_data = (unsigned char*)(tot_payload + hdr_len);
                            long restante = payload_index - hdr_len;

                            if (restante == sizeImg) {
                                char salida[256];
                                snprintf(salida, sizeof(salida), "%s", filename);
                                //mostrarImagenDesdeBuffer(salida, img_data, sizeImg);
                                
                    //-----------------------Enviar imagen por sokets ---------------------------------
                            long tamano = sizeImg;
                            char dest;
                            char archivo[128];
                            strcpy(archivo, filename);
                            //unsigned char *img_buffer = convertirImagenABuffer(archivo, &tamano);
                            
                            unsigned char *img_buffer = malloc(tamano);
                            if (img_buffer != NULL){
                                memcpy(img_buffer, img_data, tamano);
                            }
                            if (!img_buffer) {
                                printf("No se pudo leer el archivo %s\n", archivo);
                                return;
                            }
                            // Enviar cabecera: "IMG_INCOMING <dest> <size> <filename>\n"
                            char header[256];
                            snprintf(header, sizeof(header),
                                     "IMG_INCOMING %s %ld\n", archivo, tamano);
                            
                            send(cel_fd, header, strlen(header), 0);

                            // Enviar bytes
                            long enviados = 0;
                            
                            while (enviados < tamano) {
                                usleep(200000);
                                ssize_t sret = send(cel_fd, img_buffer + enviados, tamano - enviados, 0);
                                
                                if (sret <= 0) {
                                    printf("Error enviando la imagen\n");
                                    break;
                                }
                                enviados += sret;
                            }
                            free(img_buffer);
                            printf("\nImagen '%s' enviada (%ld bytes) con destino al cliente%c\n", archivo, enviados, dest);
                            return;
                    //---------------------------------------------------------------------------------
                                
                            } else {
                                printf("Tamaño inconsistente (esperado=%ld, real=%ld).\n", sizeImg, restante);
                            }
                        } else {
                            printf("Cabecera IMG_INCOMING mal formateada.\n");
                        }
                    } else {
                        if (strcmp((char*)tot_payload, "DISCONNECT") == 0 || strcmp((char*)tot_payload, "FAIL_COMM") == 0 ) {
                            printf("Se recibió señal de desconexión remota.\n");
                            should_exit = 1;
                        } else {
                            printf("     Contenido: \"%.*s\"\n", payload_index, (char*)tot_payload + 1);
                        }
                    }
                    printf("\n----Reenviando mensaje al cliente----\n");
                    send(cel_fd, tot_payload, strlen(tot_payload), 0);
                    payload_index = 0;
                    last_pkt = 0;
                }
            } else {
                printf("[RX] Paquete inválido o CRC fallido.\n");
            }
        }
    }
}



// ---------------------------------------------------------------------
// Enviar fragmentado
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

        // Esperar ack
        int counter = 0;
        int max_resends = 10;  // reintentos

        while (ack_success == 0 && counter < (max_resends * 30)) {
            leer_serial_no_bloqueante(fd);
            if (ack_success) break;
            usleep(200000);
            counter++;
            if (!(counter % 30)) {
                write(fd, full_cmd, strlen(full_cmd));
                tcdrain(fd);
            }
        }

        if (!ack_success) {
            printf("\nNo se obtuvo ACK tras %d reintentos. Fallo de comunicación.\n", max_resends);

            // manda FAIL_COMM y cierra
            enviar_fragmentado(fd, (uint8_t*)MSG_FAIL_COMM, strlen(MSG_FAIL_COMM));
            should_exit = 1;
            return -1;  // o break
        }


        printf("\r[TX] Paquete %u/%u (payload_size = %zu bytes)\n",
               pkt_id, total_pkts, chunk_size);
        fflush(stdout);
        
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
// Leer entrada de sockets
// ---------------------------------------------------------------------
// Función para recibir mensajes de un cliente (identificado por sockfd)
void recibir_mensajes(int sockfd) {
    char buffer[BUFFER_SIZE];
    
    int flags = fcntl(sockfd, F_GETFL, 0);
    fcntl(sockfd, F_SETFL, flags | O_NONBLOCK);
    
    memset(buffer, 0, BUFFER_SIZE);
    int bytes_received = recv(sockfd, buffer, BUFFER_SIZE, MSG_DONTWAIT);

    if (bytes_received > 0) {
        // 1) Checar si el mensaje indica que viene un TIFF:
        //    Ejemplo de protocolo: "IMG_INCOMING <dest> <size> <filename>\n"
        //printf("buffer: %s\n", buffer);
        if (strncmp(buffer, "IMG_INCOMING ", 13) == 0) {
            // parsear "TIFF_INCOMING <size> <filename>"
            char destChar;
            long size;
            char fileName[128];

            // Formato: IMG_INCOMING %s %ld %127s
            // Ejemplo: IMG_INCOMING A 14336 1.tiff
            int n = sscanf(buffer, "IMG_INCOMING %c %ld %127s", &destChar, &size, fileName);
            if (n == 3) {
                printf("\n=== Se reciben %ld bytes de imagen para destino %c, archivo: %s\n",
                       size, destChar, fileName);
                // Reservamos memoria
                unsigned char *img_buffer = malloc(size);
                if (!img_buffer) {
                    printf("No hay memoria para %ld bytes\n", size);
                    return;
                }
    
                printf("before while\n");
                long total_recibidos = 0;
                while (total_recibidos < size) {
                again:
                    ssize_t r = recv(sockfd, img_buffer + total_recibidos, size - total_recibidos, 0);
                    if (r <= 0) {
                        //printf("try again\n");
                        //printf("Error o desconexión al recibir imagen\n");
                        //free(img_buffer);
                        //return; // Salimos de la función
                        goto again;
                    }
                    total_recibidos += r;
                }
    
                
                char salida[256];
                snprintf(salida, sizeof(salida), "%s", fileName);
                //mostrarImagenDesdeBuffer(salida, img_buffer, size);
                
                //unsigned char *img_buf = convertirImagenABuffer(fileName,&size);
                unsigned char *img_buf = malloc(size);
                if (img_buf != NULL){
                    memcpy(img_buf, img_buffer, size);
                }
                if(!img_buf){
                    printf("No se pudo abrir la imagen\n");
                    return;
                }

                // Reenviar a la persona de destino
                // 1) Primero mandamos la cabecera: "IMG_INCOMING <destChar> <size> <filename>\n"
                //    para que el receptor sepa que vendrán <size> bytes
                char reenvioHeader[256];
                
                snprintf(reenvioHeader, sizeof(reenvioHeader),
                         "IMG_INCOMING %c %s %ld\n", destChar, fileName, size);
                //snprintf(reenvioHeader, sizeof(reenvioHeader),
                //         "IMG_INCOMING %s %ld\n", fileName, size);
                
                // Construimos el mensaje completo: [cabecera + datos imagen]
                long totalSize = strlen(reenvioHeader) + size;
                unsigned char *mensajeCompleto = malloc(totalSize);
                if (!mensajeCompleto) {
                    printf("Error sin memoria.\n");
                    free(img_buf);
                    return;
                }

                memcpy(mensajeCompleto, reenvioHeader, strlen(reenvioHeader));
                memcpy(mensajeCompleto + strlen(reenvioHeader), img_buf, size);

                printf("\nEnviando imagen '%s' de %ld bytes con destino al cliente %c...\n", fileName, size, destChar);
                enviar_fragmentado(pc_fd, mensajeCompleto, totalSize);

                free(mensajeCompleto);
                free(img_buf);
            }
        }
        // 2) Caso normal: Texto
        else {
            // Reenvío de texto al destino
            printf("\n----Reenviando al pc----\n");
            enviar_fragmentado(pc_fd, buffer, strlen(buffer));
        }

        // Manejo de "exit" para desconectar
        if (strncmp(buffer, "exit", 4) == 0) {
            printf("\nCliente desconectado...\n");
            should_exit = 1;
            return;
        }

    } 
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
    pc_fd = fd;
    
    if (fd < 0) {
        perror("Error abriendo puerto");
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

    printf("\nEsperando REQ_CONN...\n");
    
    while(!conexion_establecida){
        usleep(200000);
        leer_serial_no_bloqueante(fd);
    }

// ------------------------------------------------------------------------
// Sockets celular - rasp
// ------------------------------------------------------------------------
    
    int server_fd;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_addr_len = sizeof(client_addr);

    // 1. Crear socket TCP
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    rasp_fd = server_fd;
    
    if (server_fd < 0) {
        perror("Error al crear el socket");
        return 1;
    }

    // 2. Configurar dirección del servidor
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(PORT);
    server_addr.sin_addr.s_addr = INADDR_ANY;

    // 3. Enlazar socket al puerto
    if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("Error en bind");
        close(server_fd);
        return 1;
    }

    // 4. Escuchar conexiones entrantes
    if (listen(server_fd, MAX_CLIENTES) < 0) {
        perror("Error en listen");
        close(server_fd);
        return 1;
    }

    printf("Servidor escuchando en %s:%d...\n", SERVER_IP, PORT);
    
    // Cliente celular
    int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_addr_len);
    cel_fd = client_fd;
    
    if (client_fd < 0) {
        perror("Error al aceptar la conexión");
        return -1;
    }
        
    client_info_t *client_info = malloc(sizeof(client_info_t));
    if (!client_info) {
        perror("Error al asignar memoria para el cliente");
        close(client_fd);
        return -1;
    }
    
    client_info->client_fd = client_fd;
    client_info->client_addr = client_addr;

    
    printf("\n-------Clientes conectados--------\n");
    // Bucle
    while (1) {
        
        
        // Lectura del transceiver
        leer_serial_no_bloqueante(fd);
        if (should_exit) {
        printf("Desconexión remota. Cerrando.\n");
        break;
        }
        // Lectura de sockets
        usleep(200000);
        recibir_mensajes(client_fd);

        /*fd_set readfds;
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
                if (len > 0 && linea[len-1] == '\n') {
                    linea[len-1] = '\0';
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

                // Comando normal "send <algo>"
                else if (strncmp(linea, "send ", 5) == 0) {
                    if (!conexion_establecida) {
                        printf("Aún no se recibió REQ_CONN.\n");
                        continue;
                    }
                    char *msg = linea + 5;
                    size_t msg_len = strlen(msg);
                    enviar_fragmentado(fd, (uint8_t*)msg, msg_len);
                }
                
                }
            }
        }*/
    }

    close(fd);
    return 0;
}

