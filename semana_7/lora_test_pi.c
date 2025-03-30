#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>


const char *req_conn = "encodedtestrcv";
const char *comando_at = "AT+SEND=1,14,encodedtestrcv";  // Comando AT con la dirección 1, longitud fija 17, y el mensaje
int ack_conn = 0;
int try = 10;




/**
 * Función auxiliar para configurar el puerto serie en modo 8N1, sin control de flujo,
 * con velocidad de transmisión 'baud' (por ejemplo, 115200), y configurado para ser bloqueante.
 */
int configurar_puerto_serie(int fd, speed_t baud) {
    struct termios tty;
    memset(&tty, 0, sizeof(tty));

    // Obtener la configuración actual del puerto serie
    if (tcgetattr(fd, &tty) != 0) {
        perror("Error al obtener configuración del puerto");
        return -1;
    }

    // Configurar la velocidad de transmisión (baudios) para entrada y salida
    cfsetospeed(&tty, baud);
    cfsetispeed(&tty, baud);

    // Activar la recepción y configurar el modo local
    tty.c_cflag |= (CLOCAL | CREAD);

    // Configurar el puerto en modo 8N1: 8 bits de datos, sin paridad, 1 bit de parada
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;          // 8 bits de datos
    tty.c_cflag &= ~PARENB;      // Sin paridad
    tty.c_cflag &= ~CSTOPB;      // 1 bit de parada

    // Desactivar control de flujo por hardware
    tty.c_cflag &= ~CRTSCTS;

    // Deshabilitar el modo canónico (no se procesan señales ni se hace eco)
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);

    // Desactivar el control de flujo por software (IXON, IXOFF, IXANY)
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);

    // Deshabilitar procesamiento especial de salida
    tty.c_oflag &= ~OPOST;

    // Establecer tiempos de lectura: bloqueante hasta recibir al menos 1 byte
    tty.c_cc[VMIN]  = 1;
    tty.c_cc[VTIME] = 0;

    // Aplicar los cambios de configuración
    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        perror("Error al configurar el puerto");
        return -1;
    }

    return 0;
}

/**
 * Función para enviar un comando AT y esperar una respuesta.
 * La función verifica si la respuesta es OK o ERROR.
 */
int enviar_comando_at(int fd, const char *cmd) {
    char buffer[256];
    char resp_buffer[256];
    snprintf(buffer, sizeof(buffer), "%s\r\n", cmd);

    // Limpiar datos pendientes en el puerto antes de enviar el comando
    tcflush(fd, TCIOFLUSH);

    // Enviar el comando AT
    int bytes_escritos = write(fd, buffer, strlen(buffer));
    if (bytes_escritos < 0) {
        perror("Error al escribir en el puerto");
        return -1;
    }

    tcdrain(fd);  // Esperar a que todos los datos se transmitan

    //printf("Enviando comando: %s", buffer);

    // Leer la respuesta del módulo con un tiempo de espera (timeout)
    memset(resp_buffer, 0, sizeof(resp_buffer));
    int total_bytes = 0;
    int max_intentos = 10; // Tiempo total de espera de 1 segundo (10 intentos de 100ms)

    for (int i = 0; i < max_intentos; i++) {
        // Cambiar temporalmente el puerto a modo no bloqueante para leer datos
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        // Leer datos del puerto serie
        int n = read(fd, resp_buffer + total_bytes, sizeof(resp_buffer) - total_bytes - 1);

        // Restaurar los flags originales del puerto
        fcntl(fd, F_SETFL, flags);

        if (n > 0) {
            total_bytes += n;
            resp_buffer[total_bytes] = '\0';

            // Si la respuesta contiene OK o ERROR, terminamos la lectura
            if (strstr(resp_buffer, "+OK") || strstr(resp_buffer, "+ERROR")) {
                break;
            }
        }

        usleep(100000); // Esperar 100ms antes de intentar leer nuevamente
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

/**
 * Función para leer datos del puerto serie de manera no bloqueante e imprimirlos si se reciben.
 */
void leer_serial_no_bloqueante(int fd) {
    char buf[256];
    memset(buf, 0, sizeof(buf));

    // Configurar el puerto en modo no bloqueante para la lectura
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int n = read(fd, buf, sizeof(buf) - 1);

    // Restaurar los flags originales
    fcntl(fd, F_SETFL, flags);

    if (n > 0) {
        buf[n] = '\0';
        //printf("[RX] Datos recibidos: %s\n", buf);
        fflush(stdout);

        // Usar sscanf para extraer la palabra entre comas
        char palabra[256];
        int direccion, longitud, otro_valor1, otro_valor2;

        // El formato esperado es: +RCV=<direccion>,<longitud>,<palabra>,<otro_valor1>,<otro_valor2>
        if (sscanf(buf, "+RCV=%d,%d,%255[^,],%d,%d", &direccion, &longitud, palabra, &otro_valor1, &otro_valor2) == 5) {

            if(strcmp(palabra, req_conn) == 0){
                ack_conn = 1;
            }
            printf("[RX] Mensaje Recibido: %s\n", palabra);
        } else {
            printf("No se pudo extraer la palabra correctamente.\n");
        }
    }
}

int main(int argc, char *argv[]) {
    // Puerto serie, por defecto es /dev/ttyUSB0
    const char *dispositivo_serie = "/dev/ttyUSB0";
    if (argc > 1) {
        dispositivo_serie = argv[1]; // Permitir pasar el nombre del puerto como argumento
    }

    // Abrir el puerto serie
    int fd = open(dispositivo_serie, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        perror("Error al abrir el puerto serie");
        return 1;
    }

    // Configurar el puerto a 115200 baudios, 8N1
    if (configurar_puerto_serie(fd, B115200) < 0) {
        close(fd);
        return 1;
    }

    // Verificar que el módulo responde al comando AT
    printf("Verificando comunicación con el módulo...\n");
    if (enviar_comando_at(fd, "AT") < 0) {
        printf("Error: El módulo no responde. Verifique las conexiones y el puerto.\n");
        close(fd);
        return 1;
    }

    printf("Módulo respondiendo correctamente.\n");

    // Reiniciar el módulo (opcional)
    enviar_comando_at(fd, "AT+RESET");
    sleep(1); // Esperar un segundo para permitir que el módulo se reinicie

    // --- Configuración inicial del módulo ---
    printf("Configurando módulo LoRa...\n");

    // Establecer la dirección del módulo (este es el módulo que se conecta a un Raspberry Pi)
    if (enviar_comando_at(fd, "AT+ADDRESS=2") < 0) {
        printf("Error al configurar dirección del módulo\n");
    }

    // Establecer el mismo ID de red en ambos módulos (ID 18)
    if (enviar_comando_at(fd, "AT+NETWORKID=18") < 0) {
        printf("Error al configurar ID de red\n");
    }

    // Establecer la banda de frecuencia a 490 MHz (predeterminada en el RYLR498)
    if (enviar_comando_at(fd, "AT+BAND=490000000") < 0) {
        printf("Error al configurar banda de frecuencia\n");
    }

    // Configurar parámetros LoRa: SF=9 (spreading factor), BW=7 (125KHz), CR=1 (4/5), preámbulo=12
    if (enviar_comando_at(fd, "AT+PARAMETER=9,7,1,12") < 0) {
        printf("Error al configurar parámetros LoRa\n");
    }

    // Configurar la potencia de transmisión a 22 dBm
    if (enviar_comando_at(fd, "AT+CRFOP=22") < 0) {
        printf("Error al configurar potencia de transmisión\n");
    }

    printf("Configuración completada.\n");
    printf("Este módulo tiene ADDRESS=2\n");
    printf("Para enviar mensajes al módulo con ADDRESS=1, use 'send <texto>'\n");
    printf("Para salir del programa, escriba 'exit'\n\n");

    // Configurar el puerto en modo no bloqueante para la lectura en el bucle principal
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    char linea_entrada[256];

    while (1) {

        while(!ack_conn){

            if (try!=0){
                leer_serial_no_bloqueante(fd); //Esta funcion es la que va cambiar el ack_conn si recibe conexion del otro lora

                try -= 1;

                if(ack_conn == 1){
                    printf("Se logro establecer conexion con la LoRa de UBUNTU :3\n");
                    enviar_comando_at(fd, comando_at);
                    sleep(5);
                    break;
                }
            }

            else{

                printf("No se pudo establecer conexion con la Lora\n");
                exit(1);
            }

        }
        // 1) Leer posibles datos desde el módulo
        leer_serial_no_bloqueante(fd);

        // 2) Verificar si el usuario ha ingresado algún comando
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // Esperar 100 ms



        int rv = select(STDIN_FILENO + 1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            memset(linea_entrada, 0, sizeof(linea_entrada));
            if (fgets(linea_entrada, sizeof(linea_entrada), stdin)) {
                // Eliminar salto de línea (\n) al final de la entrada
                size_t len = strlen(linea_entrada);
                if (len > 0 && linea_entrada[len-1] == '\n') {
                    linea_entrada[len-1] = '\0';
                }

                // Si el usuario escribe 'exit', salir del programa
                if (strncmp(linea_entrada, "exit", 4) == 0) {
                    printf("Saliendo...\n");
                    break;
                } else if (strncmp(linea_entrada, "send ", 5) == 0) {
                    // Extraer el mensaje del comando
                    char *msg = linea_entrada + 5;
                    int msg_len = strlen(msg);
                    if (msg_len > 0) {
                        // Enviar el mensaje al módulo con ADDRESS=1 (Raspberry Pi)
                        char cmd[300];
                        snprintf(cmd, sizeof(cmd), "AT+SEND=1,%d,%s", msg_len, msg);
                        enviar_comando_at(fd, cmd);
                        printf("[TX] Mensaje enviado a ADDRESS=1: %s\n", msg);
                    }
                } else {
                    printf("Comando no reconocido: %s\n", linea_entrada);
                    printf("Comandos disponibles:\n");
                    printf("  send <texto>  -> Envía <texto> al ADDRESS 1\n");
                    printf("  exit          -> Salir\n");
                }
            }
        }
    }

    // Cerrar el puerto serie antes de terminar
    close(fd);
    return 0;
}
