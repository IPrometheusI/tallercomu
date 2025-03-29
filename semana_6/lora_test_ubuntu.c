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
    tty.c_cflag |= CS8;          // 8 bits
    tty.c_cflag &= ~PARENB;      // sin paridad
    tty.c_cflag &= ~CSTOPB;      // 1 bit de parada

    // Sin control de flujo por hardware
    tty.c_cflag &= ~CRTSCTS;

    // Modo canónico deshabilitado, sin eco
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);

    // Sin control de flujo por software
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);

    // Sin procesamiento especial de salida
    tty.c_oflag &= ~OPOST;

    // Ajustar tiempos de lectura (bloqueante hasta al menos 1 byte)
    tty.c_cc[VMIN]  = 1;  
    tty.c_cc[VTIME] = 0;

    // Aplicar cambios
    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        perror("tcsetattr");
        return -1;
    }

    return 0;
}

/**
 * Envía un comando AT y espera la respuesta
 * Verifica si se recibió OK o ERROR
 */
int send_at_command(int fd, const char *cmd) {
    char buffer[256];
    char resp_buffer[256];
    snprintf(buffer, sizeof(buffer), "%s\r\n", cmd);

    // Limpiar cualquier dato pendiente
    tcflush(fd, TCIOFLUSH);
    
    // Enviar comando
    int bytes_written = write(fd, buffer, strlen(buffer));
    if (bytes_written < 0) {
        perror("write failed");
        return -1;
    }
    
    tcdrain(fd);  // Esperar a que se transmita
    
    printf("Enviando: %s", buffer);
    
    // Leer respuesta con timeout
    memset(resp_buffer, 0, sizeof(resp_buffer));
    int total_bytes = 0;
    int max_attempts = 10; // 10 * 100ms = 1s timeout
    
    for (int i = 0; i < max_attempts; i++) {
        // Usar fcntl para hacer la lectura no bloqueante temporalmente
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        
        int n = read(fd, resp_buffer + total_bytes, sizeof(resp_buffer) - total_bytes - 1);
        
        // Restaurar flags originales
        fcntl(fd, F_SETFL, flags);
        
        if (n > 0) {
            total_bytes += n;
            resp_buffer[total_bytes] = '\0';
            
            // Si la respuesta termina con OK o ERROR, terminar
            if (strstr(resp_buffer, "+OK") || strstr(resp_buffer, "+ERROR")) {
                break;
            }
        }
        
        usleep(100000); // Esperar 100ms entre intentos
    }
    
    if (total_bytes > 0) {
        printf("Respuesta: %s\n", resp_buffer);
        
        if (strstr(resp_buffer, "+ERROR")) {
            return -1;
        }
        return 0;
    }
    
    printf("No se recibió respuesta\n");
    return -1;
}

/**
 * Lee el puerto serie de manera no bloqueante, si hay datos los imprime.
 */
void read_serial_nonblock(int fd) {
    char buf[256];
    memset(buf, 0, sizeof(buf));

    // Cambiar a modo no bloqueante para la lectura
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    
    int n = read(fd, buf, sizeof(buf) - 1);
    
    // Restaurar flags
    fcntl(fd, F_SETFL, flags);
    
    if (n > 0) {
        buf[n] = '\0';
        printf("[RX] %s\n", buf);
        fflush(stdout);
    }
}

int main(int argc, char *argv[]) {
    // Puerto serie, por defecto /dev/ttyUSB0
    const char *serial_device = "/dev/ttyUSB0";
    if (argc > 1) {
        serial_device = argv[1];
    }

    // Abrir el puerto
    int fd = open(serial_device, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        perror("Error al abrir puerto serie");
        return 1;
    }

    // Configurar a 115200 8N1
    if (config_serial_port(fd, B115200) < 0) {
        close(fd);
        return 1;
    }

    // Verificar que el módulo responde
    printf("Verificando comunicación con el módulo RYLR498...\n");
    if (send_at_command(fd, "AT") < 0) {
        printf("Error: El módulo no responde. Verifique las conexiones y el puerto.\n");
        close(fd);
        return 1;
    }
    
    printf("Módulo respondiendo correctamente.\n");
    
    // Reset opcional para comenzar con estado conocido
    send_at_command(fd, "AT+RESET");
    sleep(1); // Dar tiempo al reset
    
    // --- Enviar comandos AT para inicializar ---
    printf("Configurando módulo LoRa...\n");
    
    // Ajusta ADDRESS=1 para el módulo Ubuntu
    if (send_at_command(fd, "AT+ADDRESS=1") < 0) {
        printf("Error al configurar dirección\n");
    }
    
    // Mismo NETWORKID en ambos módulos (18)
    if (send_at_command(fd, "AT+NETWORKID=18") < 0) {
        printf("Error al configurar network ID\n");
    }
    
    // Banda a 490 MHz (por defecto en RYLR498)
    if (send_at_command(fd, "AT+BAND=490000000") < 0) {
        printf("Error al configurar banda de frecuencia\n");
    }
    
    // Parámetros LoRa: SF=9, BW=7(125KHz), CR=1(4/5), preámbulo=12
    if (send_at_command(fd, "AT+PARAMETER=9,7,1,12") < 0) {
        printf("Error al configurar parámetros\n");
    }
    
    // Potencia a 22 dBm
    if (send_at_command(fd, "AT+CRFOP=22") < 0) {
        printf("Error al configurar potencia\n");
    }

    printf("Configuración completada.\n");
    printf("Este módulo tiene ADDRESS=1\n");
    printf("Para enviar mensajes al módulo Raspberry Pi (ADDRESS=2), use 'send <texto>'\n");
    printf("Para salir del programa, escriba 'exit'\n\n");

    // Poner puerto en modo no bloqueante para el bucle principal
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    char input_line[256];

    while (1) {
        // 1) Leer posibles datos desde el módulo
        read_serial_nonblock(fd);

        // 2) Revisar si el usuario teclea algo
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // 100 ms

        int rv = select(STDIN_FILENO+1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            memset(input_line, 0, sizeof(input_line));
            if (fgets(input_line, sizeof(input_line), stdin)) {
                // Quitar \n
                size_t len = strlen(input_line);
                if (len > 0 && input_line[len-1] == '\n') {
                    input_line[len-1] = '\0';
                }

                if (strncmp(input_line, "exit", 4) == 0) {
                    printf("Saliendo...\n");
                    break;
                } else if (strncmp(input_line, "send ", 5) == 0) {
                    // Extraer el texto
                    char *msg = input_line + 5;
                    int msg_len = strlen(msg);
                    if (msg_len > 0) {
                        // AT+SEND=<Address>,<Length>,<Data>
                        // Enviar al módulo Raspberry Pi que tiene ADDRESS=2
                        char cmd[300];
                        snprintf(cmd, sizeof(cmd), "AT+SEND=2,%d,%s", msg_len, msg);
                        send_at_command(fd, cmd);
                        printf("[TX] Mensaje enviado a ADDRESS=2: %s\n", msg);
                    }
                } else {
                    printf("Comando no reconocido: %s\n", input_line);
                    printf("Comandos disponibles:\n");
                    printf("  send <texto>  -> Envía <texto> al ADDRESS 2\n");
                    printf("  exit          -> Salir\n");
                }
            }
        }
    }

    // Cerrar
    close(fd);
    return 0;
}