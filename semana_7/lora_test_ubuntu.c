#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>

// *** Cambiamos el mensaje de conexión a algo más claro
static const char *MSG_REQ_CONN = "REQ_CONN";
static const char *MSG_ACK_CONN = "ACK_CONN";

// Dirección a la que vamos a enviar nuestro REQ_CONN
// asumiendo que Ubuntu tiene ADDRESS=1 y la Pi tiene ADDRESS=2.
static const int DEST_ADDRESS = 2;

// Variables globales (procura en un proyecto más grande
// no abusar de globales y usar estructuras/funciones).
int ack_conn = 0;
int max_reintentos = 3;  // *** Cambia según prefieras

// --------------------------------------------------------------------------
// Configuración del puerto serie (igual que en tu código, solo ordenado)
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
    tty.c_cflag |= CS8;          // 8 bits
    tty.c_cflag &= ~PARENB;      // Sin paridad
    tty.c_cflag &= ~CSTOPB;      // 1 bit de parada
    tty.c_cflag &= ~CRTSCTS;     // Sin flow control HW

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
// Enviar un comando AT y esperar (con pequeño timeout) a que llegue algo
// con "+OK" o "+ERROR".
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

        fcntl(fd, F_SETFL, flags); // restaurar

        if (n > 0) {
            total_bytes += n;
            resp_buffer[total_bytes] = '\0';
            if (strstr(resp_buffer, "+OK") || strstr(resp_buffer, "+ERROR")) {
                break;
            }
        }
        usleep(100000); // 100ms
    }

    if (total_bytes > 0) {
        printf("Respuesta recibida: %s\n", resp_buffer);
        if (strstr(resp_buffer, "+ERROR")) {
            return -1;
        }
        return 0;
    }

    printf("No se recibió respuesta del módulo\n");
    return -1;
}

// --------------------------------------------------------------------------
// Lee de forma no bloqueante. Si detecta el MSG_ACK_CONN, setea ack_conn=1
// (porque significa que el receptor ha respondido a nuestro REQ_CONN).
void leer_serial_no_bloqueante(int fd) {
    char buf[256];
    memset(buf, 0, sizeof(buf));

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);

    fcntl(fd, F_SETFL, flags); // restaurar

    if (n > 0) {
        buf[n] = '\0';

        // Extraemos el payload del +RCV
        char palabra[256];
        int direccion, longitud, val1, val2;

        // Se espera: +RCV=<dir>,<len>,<payload>,<val1>,<val2>
        if (sscanf(buf, "+RCV=%d,%d,%255[^,],%d,%d",
                   &direccion, &longitud, palabra, &val1, &val2) == 5) 
        {
            printf("[RX] Recibido: %s\n", palabra);

            // Si recibo ACK_CONN, marco ack_conn
            if (strcmp(palabra, MSG_ACK_CONN) == 0) {
                ack_conn = 1;
                printf("¡Recibido ACK_CONN!\n");
            }
        }
    }
}

// --------------------------------------------------------------------------
// Envía el REQ_CONN a la dirección que queramos y
// reintenta hasta que reciba el ACK_CONN o se acaben los intentos.
int hacer_handshake_inicial(int fd) {
    int intentos = 0;
    while (!ack_conn && intentos < max_reintentos) {
        // Enviamos REQ_CONN a la otra dirección
        char cmd[300];
        snprintf(cmd, sizeof(cmd), "AT+SEND=%d,%ld,%s",
                 DEST_ADDRESS, strlen(MSG_REQ_CONN), MSG_REQ_CONN);

        printf("Enviando REQ_CONN... (intento %d)\n", intentos+1);
        enviar_comando_at(fd, cmd);

        // Esperamos un segundo y vemos si llegó el ACK
        for (int i = 0; i < 10; i++) {
            leer_serial_no_bloqueante(fd);
            if (ack_conn) break;
            usleep(100000);
        }

        intentos++;
    }

    if (!ack_conn) {
        printf("No se pudo establecer conexión: no se recibió ACK_CONN.\n");
        return -1;
    } else {
        printf("Handshake completado: conexión establecida.\n");
        return 0;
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

    // Verificamos que responde al "AT"
    if (enviar_comando_at(fd, "AT") < 0) {
        printf("El módulo no responde. Revisa conexiones.\n");
        close(fd);
        return 1;
    }
    printf("Módulo listo.\n");

    // Opcional: reset
    enviar_comando_at(fd, "AT+RESET");
    sleep(1);

    // Config inicial
    enviar_comando_at(fd, "AT+ADDRESS=1");     // *** Ubuntu = Address=1
    enviar_comando_at(fd, "AT+NETWORKID=18");
    enviar_comando_at(fd, "AT+BAND=490000000");
    enviar_comando_at(fd, "AT+PARAMETER=9,7,1,12");
    enviar_comando_at(fd, "AT+CRFOP=22");

    // Intentar handshake
    if (hacer_handshake_inicial(fd) < 0) {
        // Si falla, salimos
        close(fd);
        return 1;
    }

    // Bucle principal ya con la conexión establecida:
    // leer mensajes y permitir enviar
    while (1) {
        // Ver si hay datos entrantes
        leer_serial_no_bloqueante(fd);

        // Ver si el usuario escribe algo
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // 100 ms

        int rv = select(STDIN_FILENO + 1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            char linea[256];
            memset(linea, 0, sizeof(linea));
            if (fgets(linea, sizeof(linea), stdin)) {
                size_t len = strlen(linea);
                if (len > 0 && linea[len-1] == '\n') {
                    linea[len-1] = '\0';
                }
                if (strcmp(linea, "exit") == 0) {
                    printf("Saliendo...\n");
                    break;
                } else if (strncmp(linea, "send ", 5) == 0) {
                    char *msg = linea + 5;
                    int msg_len = strlen(msg);
                    if (msg_len > 0) {
                        char cmd[300];
                        snprintf(cmd, sizeof(cmd),
                                 "AT+SEND=%d,%d,%s",
                                 DEST_ADDRESS, msg_len, msg);
                        enviar_comando_at(fd, cmd);
                        printf("[TX] %s\n", msg);
                    }
                }
            }
        }
    }

    close(fd);
    return 0;
}
