#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <ctype.h>

#include "libs/crc16.h"

#define SERVER_IP "3.144.227.21"
#define SERVER_PORT 8080
#define BUFFER_SIZE 4096

int cel_fd, sockfd;

volatile sig_atomic_t running = 1;

char my_role = '?';          /* A/B/C asignado por el servidor */
char current_dest = 'A';     /* /dest                          */
volatile int auth_state = 0; /* 0 = pendiente | 1 = OK | -1 = fallo */
int logged_in = 0;           /* cambia a 1 tras LOGIN_OK       */
long long saldo_cur = 0;     /* saldo actual                   */
int need_buy = 0;            /* 1 si servidor dijo NO_SALDO    */

// ---------------------------------------------------------------------
// NUEVAS FUNCIONES AUXILIARES PARA MANEJO DE IMÁGENES
// ---------------------------------------------------------------------

/*----------------------------
 * Function: imprimirBytesEnHex
 * ----------------------------
 * Imprime bytes en hexadecimal para depuración del buffer.
 *
 * Arguments:
 *	buffer: Datos a mostrar.
 *	tamano: Tamaño total del buffer.
 *	maxBytes: Límite de bytes a imprimir.
 *
 * Return:
 *	No retorna valor.
 */
static void imprimirBytesEnHex(const unsigned char *buffer, long tamano,
                               int maxBytes) {
  long limite = (tamano < maxBytes) ? tamano : maxBytes;
  for (long i = 0; i < limite; i++) {
    printf("%02X ", buffer[i]);
  }
  if (tamano > maxBytes) {
    printf("... (y %ld bytes más)", tamano - maxBytes);
  }
  printf("\n");
}

// ---------------------------------------------------------------------
// Funciones auxiliares para convertir binario <-> ASCII-HEX (originales)
// ---------------------------------------------------------------------
/*----------------------------
 * Function: hex_encode
 * ----------------------------
 * Convierte un buffer binario a representación ASCII-HEX.
 *
 * Arguments:
 *	in: Buffer de entrada.
 *	in_len: Tamaño del buffer en bytes.
 *	out: Buffer de salida (ASCII).
 *
 * Return:
 *	No retorna valor.
 */
static void hex_encode(const uint8_t *in, size_t in_len, char *out) {
  static const char *hex_digits = "0123456789ABCDEF";
  for (size_t i = 0; i < in_len; i++) {
    uint8_t b = in[i];
    out[i * 2] = hex_digits[(b >> 4) & 0x0F];
    out[i * 2 + 1] = hex_digits[b & 0x0F];
  }
  out[in_len * 2] = '\0';
}

/*----------------------------
 * Function: hex_decode
 * ----------------------------
 * Convierte una cadena ASCII-HEX a bytes binarios.
 *
 * Arguments:
 *	in: Cadena hex de entrada.
 *	in_len: Longitud de la cadena.
 *	out: Buffer de salida binario.
 *
 * Return:
 *	Longitud decodificada o -1 si falla.
 */
static int hex_decode(const char *in, size_t in_len, uint8_t *out) {
  if (in_len % 2 != 0) {
    return -1;
  }
  int out_len = (int)(in_len / 2);

  for (int i = 0; i < out_len; i++) {
    char c1 = in[i * 2];
    char c2 = in[i * 2 + 1];
    uint8_t nib1, nib2;

    if (c1 >= '0' && c1 <= '9')
      nib1 = c1 - '0';
    else if (c1 >= 'A' && c1 <= 'F')
      nib1 = c1 - 'A' + 10;
    else if (c1 >= 'a' && c1 <= 'f')
      nib1 = c1 - 'a' + 10;
    else
      return -1;

    if (c2 >= '0' && c2 <= '9')
      nib2 = c2 - '0';
    else if (c2 >= 'A' && c2 <= 'F')
      nib2 = c2 - 'A' + 10;
    else if (c2 >= 'a' && c2 <= 'f')
      nib2 = c2 - 'a' + 10;
    else
      return -1;

    out[i] = (nib1 << 4) | nib2;
  }

  return out_len;
}
// ---------------------------------------------------------------------

static const char *MSG_REQ_CONN = "REQ_CONN";
static const char *MSG_ACK_CONN = "ACK_CONN";
static const char *MSG_FAIL_COMM =
    "FAIL_COMM"; // Para fallo de reenvio de paquetes

// Parámetros del protocolo
#define PACKET_START 0x02
#define PACKET_END 0x03
#define MAX_PACKET_LEN 240
#define MAX_PAYLOAD 100
#define BAR_LENGTH 40
#define MAX_ENTER 1024

// Aumentar si piensas enviar imágenes mayores a 2KB

#define MAX_CONC (5 * 1024 * 1024) // 5 MiB = 5 * 1024 * 1024 = 5,242,880 bytes

// Bandera que indica si se debe salir del bucle debido a un disconnect del otro
// LoRA
static int should_exit = 0;

int last_pkt = 0;

static uint8_t tot_payload[MAX_CONC] = {0};
uint16_t payload_index = 0;

int ack_success = 0;
static const char *MSG_SUCCESS = "SUCCESS";

static const int MY_ADDRESS = 1;   // Ubuntu
static const int DEST_ADDRESS = 2; // Pi

static int ack_conn = 0;
static int max_reintentos = 5;

// ---------------------------------------------------------------------
// Variables y constantes para sockets
// ---------------------------------------------------------------------

// ---------------------------------------------------------------------
/*----------------------------
 * Function: configurar_puerto_serie
 * ----------------------------
 * Configura el puerto serie con parámetros de comunicación.
 *
 * Arguments:
 *	fd: Descriptor del puerto serie.
 *	baud: Velocidad en baudios.
 *
 * Return:
 *	0 si se configura correctamente, -1 si falla.
 */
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

  tty.c_cc[VMIN] = 1;
  tty.c_cc[VTIME] = 0;

  if (tcsetattr(fd, TCSANOW, &tty) != 0) {
    perror("Error al configurar el puerto");
    return -1;
  }
  return 0;
}

/*----------------------------
 * Function: enviar_comando_at
 * ----------------------------
 * Envía un comando AT y espera una respuesta válida.
 *
 * Arguments:
 *	fd: Descriptor del puerto serie.
 *	cmd: Comando AT a enviar.
 *
 * Return:
 *	0 si hay respuesta OK, -1 si falla.
 */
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
/*----------------------------
 * Function: construir_paquete
 * ----------------------------
 * Construye un paquete con encabezado, payload y CRC.
 *
 * Arguments:
 *	pkt_id: Id del paquete.
 *	total_pkts: Total de paquetes en la transmisión.
 *	payload: Datos del paquete.
 *	payload_len: Tamaño del payload.
 *	out_packet: Buffer de salida para el paquete.
 *	out_packet_len: Salida con el tamaño del paquete.
 *
 * Return:
 *	0 si se construye correctamente, -1 si hay error.
 */
int construir_paquete(uint16_t pkt_id, uint16_t total_pkts,
                      const uint8_t *payload, uint16_t payload_len,
                      uint8_t *out_packet, uint16_t *out_packet_len) {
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
  out_packet[pos_crc] = (uint8_t)(crc & 0xFF);
  out_packet[pos_crc + 1] = (uint8_t)((crc >> 8) & 0xFF);

  out_packet[pos_crc + 2] = PACKET_END;

  *out_packet_len = pos_crc + 3;
  if (*out_packet_len > MAX_PACKET_LEN) {
    return -1;
  }

  return 0;
}

/*----------------------------
 * Function: parsear_paquete
 * ----------------------------
 * Valida y extrae campos de un paquete recibido.
 *
 * Arguments:
 *	buf: Buffer con el paquete.
 *	len: Longitud del buffer.
 *	out_id: Salida con el id del paquete.
 *	out_total: Salida con el total de paquetes.
 *	out_payload: Salida con el payload.
 *	out_payload_len: Salida con el tamaño del payload.
 *
 * Return:
 *	0 si el paquete es válido, -1 si falla la validación.
 */
int parsear_paquete(const uint8_t *buf, int len, uint16_t *out_id,
                    uint16_t *out_total, uint8_t *out_payload,
                    uint16_t *out_payload_len) {
  if (len < 10)
    return -1;
  if (buf[0] != PACKET_START)
    return -1;
  if (buf[len - 1] != PACKET_END)
    return -1;

  *out_id = buf[1] | (buf[2] << 8);
  *out_total = buf[3] | (buf[4] << 8);
  *out_payload_len = buf[5] | (buf[6] << 8);

  if (*out_payload_len > MAX_PAYLOAD)
    return -1;

  int pos_crc = 7 + (*out_payload_len);
  if (pos_crc + 2 > len - 1)
    return -1;

  memcpy(out_payload, &buf[7], *out_payload_len);

  uint16_t crc_rx = buf[pos_crc] | (buf[pos_crc + 1] << 8);
  uint16_t crc_calc = crc16(out_payload, *out_payload_len);
  if (crc_rx != crc_calc)
    return -1;

  return 0;
}

// ---------------------------------------------------------------------
// Lectura no bloqueante del puerto para detectar ACK_CONN o paquetes
// ---------------------------------------------------------------------
/*----------------------------
 * Function: leer_serial_no_bloqueante
 * ----------------------------
 * Lee el puerto serie y reconstruye el payload acumulado.
 *
 * Arguments:
 *	fd: Descriptor del puerto serie.
 *
 * Return:
 *	No retorna valor.
 */
static void leer_serial_no_bloqueante(int fd) {
  char buf[512];
  memset(buf, 0, sizeof(buf));
  int flags = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, flags | O_NONBLOCK);

  int n = read(fd, buf, sizeof(buf) - 1);
  fcntl(fd, F_SETFL, flags);

  if (n <= 0)
    return;
  buf[n] = '\0';

  int direccion, length, val1, val2;
  char payload_ascii[512];
  // printf("buffer: %s\n", buf);
  if (sscanf(buf, "+OK\r\n+RCV=%d,%d,%511[^,],%d,%d", &direccion, &length,
             payload_ascii, &val1, &val2) == 5 ||
      sscanf(buf, "+RCV=%d,%d,%511[^,],%d,%d", &direccion, &length,
             payload_ascii, &val1, &val2) == 5) {
    if (strcmp(payload_ascii, MSG_SUCCESS) == 0) {
      ack_success = 1;
      return;
    }
    if (strcmp(payload_ascii, MSG_ACK_CONN) == 0) {
      ack_conn = 1;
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

      if (parsear_paquete(packet_bin, decoded_len, &pid, &tot, real_payload,
                          &real_len) == 0) {
        // Reiniciar buffer y contador en nuevo mensaje
        if (pid == 1) {
          payload_index = 0;
          memset(tot_payload, 0, sizeof(tot_payload));
          last_pkt = 0;
        }

        if (pid != last_pkt) {
          printf("\r[RX] Paquete %u/%u payload_size = %u. CRC OK.              "
                 "        \n",
                 pid, tot, real_len);
          fflush(stdout);

          memcpy(tot_payload + payload_index, real_payload, real_len);
          payload_index += real_len;
          last_pkt = pid;
        }

        // Confirmación
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s", DEST_ADDRESS,
                 strlen(MSG_SUCCESS), MSG_SUCCESS);
        enviar_comando_at(fd, cmd);

        // Progreso
        if (pid <= tot) {
          int progress = pid * BAR_LENGTH / tot;
          printf("\r[");
          for (int j = 0; j < BAR_LENGTH; j++)
            printf(j < progress ? "#" : " ");
          printf("] %d%%", pid * 100 / tot);
          fflush(stdout);
        }

        if (pid == tot) {
          printf("\n     ** Último paquete de la tanda **\n");
          printf("     Contenido total recibido (%d bytes).\n", payload_index);

          tot_payload[payload_index] = '\0';
          if (strncmp((char *)tot_payload, "TIFF_INCOMING ", 13) == 0) {
            char filename[128];
            long sizeImg = 0;
            char destChar;
            char *primera_linea = strtok((char *)tot_payload, "\n");
            if (primera_linea &&
                sscanf(primera_linea, "TIFF_INCOMING %c %127s %ld", &destChar,
                       filename, &sizeImg) == 3) {
              long hdr_len = strlen(primera_linea) + 1;
              unsigned char *img_data =
                  (unsigned char *)(tot_payload + hdr_len);
              long restante = payload_index - hdr_len;

              if (restante == sizeImg) {
                char salida[256];
                snprintf(salida, sizeof(salida), "%s", filename);
                // mostrarImagenDesdeBuffer(salida, img_data, sizeImg);

                //-----------------------Enviar imagen por sokets
                //---------------------------------

                long tamano = sizeImg;
                char dst;
                dst = destChar;

                char archivo[128];
                strcpy(archivo, filename);
                // unsigned char *img_buffer = convertirImagenABuffer(archivo,
                // &tamano);

                unsigned char *img_buffer = malloc(tamano);
                if (img_buffer != NULL) {
                  memcpy(img_buffer, img_data, tamano);
                }

                if (!img_buffer) {
                  printf("No se pudo leer el archivo %s\n", archivo);
                  return;
                }
                // Enviar cabecera: "IMG_INCOMING <size> <filename>\n"
                char header[256];
                snprintf(header, sizeof(header), "TIFF_INCOMING %c %ld %s\n",
                         dst, tamano, archivo);

                // Enviar bytes
                long enviados = 0;

                send(sockfd, header, strlen(header), 0);
                while (enviados < tamano) {
                  ssize_t sret =
                      send(sockfd, img_buffer + enviados, tamano - enviados, 0);

                  if (sret <= 0) {
                    printf("Error enviando la imagen\n");
                    break;
                  }
                  enviados += sret;
                }
                free(img_buffer);
                printf("\nImagen '%s' enviada (%ld bytes) con destino al "
                       "cliente %c\n",
                       archivo, enviados, destChar);
                return;

                //---------------------------------------------------------------------------------

              } else {
                printf("La cantidad de bytes recibidos (%ld) no coincide con "
                       "lo indicado (%ld)\n",
                       restante, sizeImg);
              }
            } else {
              printf("Formato de cabecera TIFF_INCOMING inválido.\n");
            }
          } else {
            if (strcmp((char *)tot_payload, "DISCONNECT") == 0 ||
                strcmp((char *)tot_payload, "FAIL_COMM") == 0) {
              printf("Se recibió señal de desconexión remota.\n");
              should_exit = 1;
            } else {
              printf("     Contenido: %.*s\n", payload_index,
                     (char *)tot_payload);

              char primerChar = tot_payload[0];
              printf("\n-------Reenviando al server--------\n");

              //-------------------Reenvio al
              //destinatario-----------------------

              // printf("sockfd: %d\n", sockfd);
              send(sockfd, tot_payload, (size_t)payload_index, 0);

              //-----------------------------------------------------------------
            }
          }

          // Reiniciar para próxima tanda
          payload_index = 0;
          last_pkt = 0;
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
/*----------------------------
 * Function: enviar_fragmentado
 * ----------------------------
 * Envía datos fragmentados usando el protocolo LoRa.
 *
 * Arguments:
 *	fd: Descriptor del puerto serie.
 *	data: Buffer de datos a enviar.
 *	data_len: Tamaño del buffer.
 *
 * Return:
 *	0 si finaliza el envío, -1 si falla.
 */
int enviar_fragmentado(int fd, const uint8_t *data, size_t data_len) {
  int tot_reenvios = 0;
  char msg[128];
  uint16_t total_pkts = (uint16_t)(data_len / MAX_PAYLOAD);
  if (data_len % MAX_PAYLOAD != 0)
    total_pkts++;
  if (total_pkts == 0)
    total_pkts = 1;

  printf("Enviando en %u paquetes...\n", total_pkts);

  uint16_t pkt_id = 1;
  size_t offset = 0;

  while (pkt_id <= total_pkts) {
    ack_success = 0;
    size_t chunk_size = data_len - offset;
    if (chunk_size > MAX_PAYLOAD)
      chunk_size = MAX_PAYLOAD;

    uint8_t packet_bin[256];
    uint16_t packet_len = 0;

    if (construir_paquete(pkt_id, total_pkts, &data[offset],
                          (uint16_t)chunk_size, packet_bin, &packet_len) < 0) {
      fprintf(stderr, "Error construyendo paquete.\n");
      return -1;
    }

    char hex_str[512];
    hex_encode(packet_bin, packet_len, hex_str);
    int hex_len = (int)strlen(hex_str);

    char full_cmd[600];
    snprintf(full_cmd, sizeof(full_cmd), "AT+SEND=%d,%d,%s\r\n", DEST_ADDRESS,
             hex_len, hex_str);

    int bytes_written = write(fd, full_cmd, strlen(full_cmd));
    tcdrain(fd);
    if (bytes_written < 0) {
      perror("Error al escribir full_cmd");
      return -1;
    }

    // Esperar el "SUCCESS" del receptor
    int counter = 0;
    int max_resends = 10;         // N° máximo de reintentos
    int resend_delay_cycles = 30; // Cada cuántos ciclos reenvías

    while (!ack_success && counter < (max_resends * resend_delay_cycles)) {
      leer_serial_no_bloqueante(fd);
      if (ack_success) {
        break;
      }
      usleep(200000);

      counter++;
      // Cada 'resend_delay_cycles' iteraciones, reenvía
      if (counter % resend_delay_cycles == 0) {
        tot_reenvios++;
        write(fd, full_cmd, strlen(full_cmd));
        tcdrain(fd);
      }
      // printf("Enviando\n");
    }

    // si tras esos reintentos sigue sin ack_success, cortamos
    if (!ack_success) {
      printf("\nNo se obtuvo ACK tras %d reintentos. Fallo de comunicación.\n",
             max_resends);
      snprintf(msg, sizeof(msg), "MSG_RESUME %u %u %d\n", pkt_id, total_pkts,
               tot_reenvios);
      send(sockfd, (uint8_t *)msg, strlen(msg), 0);
      usleep(5000000);
      send(sockfd, (uint8_t *)MSG_FAIL_COMM, strlen(MSG_FAIL_COMM), 0);
      return 0; // Y cortas la función para que no siga.
    }

    // Caso contrario, si sí hubo ACK, seguimos con la transmisión normal:
    printf("\r[TX] Paquete %u/%u (payload_size = %zu bytes)                    "
           "        \n",
           pkt_id, total_pkts, chunk_size);
    fflush(stdout);

    // Barra de progreso
    if (pkt_id <= total_pkts) {
      int progress = pkt_id * BAR_LENGTH / total_pkts;
      printf("\r[");
      for (int j = 0; j < BAR_LENGTH; j++) {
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
  snprintf(msg, sizeof(msg), "MSG_RESUME %u %u %d\n", pkt_id - 1, total_pkts,
           tot_reenvios);
  send(sockfd, (uint8_t *)msg, strlen(msg), 0);
  printf("\nEnvío completado\n");
  return 0;
}

// ---------------------------------------------------------------------
// Enviar REQ_CONN y esperar ACK_CONN
// ---------------------------------------------------------------------
/*----------------------------
 * Function: hacer_handshake_inicial
 * ----------------------------
 * Realiza el handshake REQ_CONN/ACK_CONN con el otro nodo.
 *
 * Arguments:
 *	fd: Descriptor del puerto serie.
 *
 * Return:
 *	0 si el handshake es exitoso, -1 si falla.
 */
int hacer_handshake_inicial(int fd) {
  ack_conn = 0;
  int intentos = 0;

  while (!ack_conn && intentos < max_reintentos) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s", DEST_ADDRESS,
             strlen(MSG_REQ_CONN), MSG_REQ_CONN);

    printf("Enviando REQ_CONN (intento %d)\n", intentos + 1);
    enviar_comando_at(fd, cmd);

    // Espera 1 segundo, leyendo en cada iteración
    for (int i = 0; i < 10; i++) {
      leer_serial_no_bloqueante(fd);
      if (ack_conn)
        break;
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
// Leer entrada de sockets
// ---------------------------------------------------------------------
// Función para recibir mensajes de un cliente (identificado por sockfd)
/*----------------------------
 * Function: recibir_mensajes
 * ----------------------------
 * Lee mensajes del socket y los reenvía por LoRa.
 *
 * Arguments:
 *	sockfd: Descriptor del socket TCP.
 *
 * Return:
 *	No retorna valor.
 */
void recibir_mensajes(int sockfd) {
  char buffer[BUFFER_SIZE];

  int flags = fcntl(sockfd, F_GETFL, 0);
  fcntl(sockfd, F_SETFL, flags | O_NONBLOCK);

  memset(buffer, 0, BUFFER_SIZE);
  int bytes_received = recv(sockfd, buffer, BUFFER_SIZE, MSG_DONTWAIT);

  if (bytes_received > 0) {
    // 1) Checar si el mensaje indica que viene un TIFF:
    //    Ejemplo de protocolo: "TIFF_INCOMING X <size> <filename>\n"
    // printf("buffer: %s\n", buffer);
    if (strncmp(buffer, "TIFF_INCOMING ", 13) == 0) {
      // parsear "TIFF_INCOMING <size> <filename>"
      char destChar;
      long size;
      char fileName[128];

      // Formato: TIFF_INCOMING %c %ld %127s
      // Ejemplo: TIFF_INCOMING A 14336 1.tiff
      int n = sscanf(buffer, "TIFF_INCOMING %ld %127s", &size, fileName);
      if (n == 2) {
        printf("\n=== Se reciben %ld bytes de imagen para destino al celular, "
               "archivo: %s\n",
               size, fileName);

        // Reservamos memoria
        unsigned char *img_buffer = malloc(size);
        if (!img_buffer) {
          printf("No hay memoria para %ld bytes\n", size);
          return;
        }

        // printf("before while\n");
        long total_recibidos = 0;
        while (total_recibidos < size) {
        again:
          usleep(200000);
          ssize_t r = recv(sockfd, img_buffer + total_recibidos,
                           size - total_recibidos, 0);
          if (r <= 0) {
            printf("try again\n");
            // printf("Error o desconexión al recibir imagen\n");
            // free(img_buffer);
            // return; // Salimos de la función
            goto again;
          }
          total_recibidos += r;
        }

        char salida[256];
        snprintf(salida, sizeof(salida), "%s", fileName);

        unsigned char *img_buf = malloc(size);
        if (img_buf != NULL) {
          memcpy(img_buf, img_buffer, size);
        }
        if (!img_buf) {
          printf("No se pudo abrir la imagen\n");
          return;
        }

        // Reenviar a la persona de destino

        char reenvioHeader[256];
        snprintf(reenvioHeader, sizeof(reenvioHeader), "TIFF_INCOMING %s %ld\n",
                 fileName, size);

        long enviados = 0;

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

        printf("\nEnviando imagen '%s' de %ld bytes al destino al celular...\n",
               fileName, size);
        enviar_fragmentado(cel_fd, mensajeCompleto, totalSize);

        free(mensajeCompleto);
        free(img_buf);
        return;
      }
    } else if (strncmp(buffer, "EXIT", 4) == 0) {
      should_exit = 1;
      return;
    }
    // 2) Caso normal: Texto
    else {
      // Reenvío de texto al destino
      char primerChar = buffer[0];
      printf("\n-------Reenviando al celular --------\n");

      //-------------------Reenvio al destinatario-----------------------

      enviar_fragmentado(cel_fd, (const uint8_t *)buffer, strlen(buffer));

      //-----------------------------------------------------------------
    }
  }
}

// ---------------------------------------------------------------------
// MAIN
// ---------------------------------------------------------------------
/*----------------------------
 * Function: main
 * ----------------------------
 * Configura el transceptor LoRa y el cliente TCP en Ubuntu.
 *
 * Arguments:
 *	argc: Cantidad de argumentos.
 *	argv: Arreglo de argumentos.
 *
 * Return:
 *	0 si finaliza correctamente, 1 si ocurre un error.
 */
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
  cel_fd = fd;

  struct sockaddr_in server_addr;
  char buffer[BUFFER_SIZE];

reconnect:
  // 1. Crear socket TCP
  sockfd = socket(AF_INET, SOCK_STREAM, 0);
  if (sockfd < 0) {
    perror("Error al crear el socket");
    return 1;
  }

  // 2. Configurar dirección del servidor
  memset(&server_addr, 0, sizeof(server_addr));
  server_addr.sin_family = AF_INET;
  server_addr.sin_port = htons(SERVER_PORT);

  if (inet_pton(AF_INET, SERVER_IP, &server_addr.sin_addr) <= 0) {
    perror("Error en inet_pton");
    close(sockfd);
    return 1;
  }

  // 3. Conectar con el servidor
  if (connect(sockfd, (struct sockaddr *)&server_addr, sizeof(server_addr)) <
      0) {
    perror("Error al conectar con el servidor");
    close(sockfd);
    return 1;
  }

  printf("Conectado al servidor en %s:%d\n", SERVER_IP, SERVER_PORT);

  // Bucle principal
  while (1) {
    leer_serial_no_bloqueante(fd);

    if (should_exit) {
      printf("Desconexión remota. Cerrando.\n");
      should_exit = 0;
      close(sockfd);
      goto reconnect;
    }

    usleep(200000);
    recibir_mensajes(sockfd);
  }

  close(fd);
  return 0;
}
