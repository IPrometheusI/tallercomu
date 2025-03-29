#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>

/**
 * Función auxiliar para configurar el puerto serie en modo 8N1, sin control de flujo,
 * con velocidad de 'baud' (e.g. 115200), bloqueante.
 */
int config_serial_port(int fd, speed_t baud) {
    struct termios tty;
    memset(&tty, 0, sizeof(tty));

    if (tcgetattr(fd, &tty) != 0) {
        perror("tcgetattr");
        return -1;
    }

    // Configurar velocidad de entrada y salida
    cfsetospeed(&tty, baud);
    cfsetispeed(&tty, baud);

    // Control local: habilitar recepción, modo local
    tty.c_cflag |= (CLOCAL | CREAD);

    // Configurar 8N1
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;        // 8 bits
    tty.c_cflag &= ~PARENB;    // sin paridad
    tty.c_cflag &= ~CSTOPB;    // 1 bit de parada

    // Sin control de flujo por hardware
    tty.c_cflag &= ~CRTSCTS;

    // Modo canonico deshabilitado, sin eco
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);

    // Sin control de flujo por software
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);

    // Por simplicidad, sin procesamiento especial en la salida
    tty.c_oflag &= ~OPOST;

    // Ajustar tiempos de lectura (bloqueante hasta que haya por lo menos 1 byte)
    tty.c_cc[VMIN]  = 1;  // mínimo 1 byte para desbloquear lectura
    tty.c_cc[VTIME] = 0;  // sin timeout

    // Aplicar cambios
    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        perror("tcsetattr");
        return -1;
    }

    return 0;
}

/**
 * Envía un comando AT y espera un breve tiempo. 
 * En código real, convendría leer la respuesta y verificar el "+OK" o el eventual error.
 */
void send_at_command(int fd, const char *cmd) {
    // Agregar "\r\n" al final
    char buffer[256];
    snprintf(buffer, sizeof(buffer), "%s\r\n", cmd);

    write(fd, buffer, strlen(buffer));
    tcdrain(fd);  // Esperar a que se transmita
    usleep(200000); // Pequeña pausa para que el módulo responda (200ms)
}

/**
 * Lee el puerto serie de manera no bloqueante, si hay datos los imprime.
 * Para un ejemplo simple, se hace sin hilos, en cada iteración del main.
 */
void read_serial_nonblock(int fd) {
    char buf[256];
    memset(buf, 0, sizeof(buf));

    int n = read(fd, buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        // Mostrar lo que se recibe: 
        // En caso de recibir +RCV=..., aparecerá por aquí.
        printf("[RX] %s\n", buf);
        fflush(stdout);
    }
}

int main(int argc, char *argv[]) {
    // --- 1) Abrir el puerto serie ---
    // Ajusta el dispositivo a tu caso (/dev/ttyUSB0, /dev/ttyUSB1, /dev/ttyS0, etc.)
    const char *serial_device = "/dev/ttyUSB0";
    if (argc > 1) {
        serial_device = argv[1];
    }

    int fd = open(serial_device, O_RDWR | O_NOCTTY | O_NDELAY);
    if (fd < 0) {
        perror("open");
        return 1;
    }

    // Poner en modo bloqueante antes de configurar
    fcntl(fd, F_SETFL, 0);

    // --- 2) Configurar el puerto serie a 115200 baudios 8N1 ---
    if (config_serial_port(fd, B115200) < 0) {
        close(fd);
        return 1;
    }

    // --- 3) Enviar comandos AT para configurar el módulo ---
    // (Ajusta los valores a tus necesidades y frecuencias permitidas en tu región)
    
    // a) Reiniciar (opcional)
    // send_at_command(fd, "AT+RESET"); // Esperar unos ms y luego ...
    // Podemos leer la respuesta +READY, si se desea
    
    // b) Dirección local (ADDRESS=2). El otro módulo podría ser ADDRESS=1
    send_at_command(fd, "AT+ADDRESS=2");

    // c) NETWORKID igual en ambos (por defecto 18). Lo fijamos a 18:
    send_at_command(fd, "AT+NETWORKID=18");

    // d) Banda de frecuencia (para RYLR498 es 490 MHz por defecto, 
    //    pero también soporta 433 MHz y se indica en la documentación 
    //    que puede llegar hasta ~525). 
    //    A modo de ejemplo, ponemos 490 MHz y lo memorizamos:
    //    (Si lo tuyo es otra frecuencia, ajusta a la que necesites)
    send_at_command(fd, "AT+BAND=490000000,M");

    // e) Parámetros LoRa: SF=9, BW=7(125 kHz), CR=1(4/5), preámbulo=12
    send_at_command(fd, "AT+PARAMETER=9,7,1,12");

    // f) Potencia de salida a 22 dBm
    send_at_command(fd, "AT+CRFOP=22");

    printf("Configuracion AT completada.\n");
    fflush(stdout);

    // --- Bucle principal ---
    printf("Programa interactivo. Comandos disponibles:\n");
    printf("  send <texto>  -> Envía <texto> al ADDRESS 1\n");
    printf("  exit          -> Sale del programa\n\n");

    // Buffer para leer del teclado
    char input_line[256];

    while (1) {
        // 1) Revisar si llega algo por el puerto serie (si hay un +RCV por ejemplo).
        read_serial_nonblock(fd);

        // 2) Revisar si el usuario teclea algo por stdin
        //    Para no bloquear, podemos usar select() o hacer un simple truco con
        //    fcntl en stdin. Para el ejemplo, usaremos un approach sencillo:
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // 100 ms

        int rv = select(STDIN_FILENO+1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            // Hay entrada de teclado
            memset(input_line, 0, sizeof(input_line));
            if (fgets(input_line, sizeof(input_line), stdin)) {
                // Quitar salto de línea
                size_t len = strlen(input_line);
                if (len > 0 && input_line[len-1] == '\n') {
                    input_line[len-1] = '\0';
                }
                
                // Parsear
                if (strncmp(input_line, "exit", 4) == 0) {
                    printf("Saliendo...\n");
                    break;
                } else if (strncmp(input_line, "send ", 5) == 0) {
                    // Enviar el resto de la línea
                    char *msg = input_line + 5;
                    int msg_len = strlen(msg);
                    if (msg_len > 0) {
                        // Ejemplo: AT+SEND=<Address>,<Length>,<Data>
                        char cmd[300];
                        snprintf(cmd, sizeof(cmd), "AT+SEND=2,%d,%s", msg_len, msg);
                        send_at_command(fd, cmd);
                        printf("[TX] %s\n", msg);
                    }
                } else {
                    printf("Comando no reconocido: %s\n", input_line);
                }
            }
        }
        // Repetir (pasa de nuevo a leer del puerto serie, etc.)
    }

    // Cerrar el puerto
    close(fd);
    return 0;
}
