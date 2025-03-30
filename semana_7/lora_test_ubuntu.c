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
const char *comando_at = "AT+SEND=2,14,encodedtestrcv";  // Comando AT con la dirección 1, longitud fija 17, y el mensaje
int ack_conn = 0;
int try = 10;

/**
 * Función para configurar el puerto serie en modo 8N1 (8 bits de datos, sin paridad, 1 bit de parada)
 * sin control de flujo, con velocidad de transmisión 'baud' (por ejemplo, 115200), y en modo bloqueante.
 */
int configurar_puerto_serie(int fd, speed_t baud) {
    struct termios tty;
    memset(&tty, 0, sizeof(tty));

    // Obtener la configuración actual del puerto serie
    if (tcgetattr(fd, &tty) != 0) {
        perror("Error al obtener configuración del puerto");
        return -1;
    }

    // Configurar la velocidad de transmisión
    cfsetospeed(&tty, baud);
    cfsetispeed(&tty, baud);

    // Configurar el puerto para que reciba datos y funcione en modo local
    tty.c_cflag |= (CLOCAL | CREAD);

    // Configurar los parámetros 8N1 (8 bits de datos, sin paridad, 1 bit de parada)
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;          // 8 bits de datos
    tty.c_cflag &= ~PARENB;      // Sin paridad
    tty.c_cflag &= ~CSTOPB;      // 1 bit de parada

    // Sin control de flujo por hardware
    tty.c_cflag &= ~CRTSCTS;

    // Deshabilitar el modo canónico y el eco (sin procesamiento especial de entrada)
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);

    // Deshabilitar el control de flujo por software
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);

    // Sin procesamiento especial de salida
    tty.c_oflag &= ~OPOST;

    // Ajustar el tiempo de lectura (modo bloqueante hasta que se reciba al menos 1 byte)
    tty.c_cc[VMIN]  = 1;
    tty.c_cc[VTIME] = 0;

    // Aplicar los cambios
    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        perror("Error al configurar el puerto");
        return -1;
    }

    return 0;
}

/**
 * Función para enviar un comando AT y esperar la respuesta.
 * Verifica si la respuesta es OK o ERROR.
 */
int enviar_comando_at(int fd, const char *cmd) {
    char buffer[256];
    char resp_buffer[256];
    snprintf(buffer, sizeof(buffer), "%s\r\n", cmd);

    // Limpiar cualquier dato pendiente en el puerto
    tcflush(fd, TCIOFLUSH);

    // Enviar el comando AT
    int bytes_escritos = write(fd, buffer, strlen(buffer));
    if (bytes_escritos < 0) {
        perror("Error al escribir en el puerto");
        return -1;
    }

    tcdrain(fd);  // Esperar a que se transmita

    //printf("Enviando comando: %s", buffer);

    // Leer la respuesta del módulo
    memset(resp_buffer, 0, sizeof(resp_buffer));
    int total_bytes = 0;
    int max_intentos = 10; // Intentos con intervalo de 100ms (total 1 segundo de espera)

    for (int i = 0; i < max_intentos; i++) {
        // Configurar el puerto como no bloqueante temporalmente para la lectura
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        int n = read(fd, resp_buffer + total_bytes, sizeof(resp_buffer) - total_bytes - 1);

        // Restaurar los flags originales
        fcntl(fd, F_SETFL, flags);

        if (n > 0) {
            total_bytes += n;
            resp_buffer[total_bytes] = '\0';

            // Si la respuesta termina con OK o ERROR, se termina la lectura
            if (strstr(resp_buffer, "+OK") || strstr(resp_buffer, "+ERROR")) {
                break;
            }
        }

        usleep(100000); // Esperar 100ms antes de intentar nuevamente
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
 * Función para leer datos del puerto serie de manera no bloqueante e imprimirlos.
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
    // Dispositivo del puerto serie, por defecto es /dev/ttyUSB0
    const char *dispositivo_serie = "/dev/ttyUSB0";
    if (argc > 1) {
        dispositivo_serie = argv[1]; // Permitir que el usuario pase el puerto serie como argumento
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
    sleep(1); // Esperar un segundo para que el módulo se reinicie

    // --- Configuración del módulo ---
    printf("Configurando módulo LoRa...\n");

    // Configurar dirección del módulo
    if (enviar_comando_at(fd, "AT+ADDRESS=1") < 0) {
        printf("Error al configurar dirección\n");
    }

    // Configurar el mismo ID de red en ambos módulos
    if (enviar_comando_at(fd, "AT+NETWORKID=18") < 0) {
        printf("Error al configurar ID de red\n");
    }

    // Configurar la frecuencia de operación
    if (enviar_comando_at(fd, "AT+BAND=490000000") < 0) {
        printf("Error al configurar banda de frecuencia\n");
    }

    // Configurar los parámetros LoRa (spread factor, ancho de banda, etc.)
    if (enviar_comando_at(fd, "AT+PARAMETER=9,7,1,12") < 0) {
        printf("Error al configurar parámetros LoRa\n");
    }

    // Configurar potencia de transmisión
    if (enviar_comando_at(fd, "AT+CRFOP=22") < 0) {
        printf("Error al configurar potencia\n");
    }

    printf("Configuración completada.\n");

    // Hacer el puerto serie no bloqueante para el bucle principal
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    char linea_entrada[256];

    while (1) {
        // 1) Leer posibles datos del módulo
        leer_serial_no_bloqueante(fd);

        // 2) Verificar si el usuario ha ingresado algo por teclado
        fd_set readfds;
        struct timeval tv;
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // Esperar 100 ms

     

        while(!ack_conn){


            if (try!=0){
                enviar_comando_at(fd, comando_at);
                sleep(5);
                leer_serial_no_bloqueante(fd); //Esta funcion es la que va cambiar el ack_conn si recibe conexion del otro lora
                try -= 1;

                if(ack_conn == 1){
                    printf("Se logro establecer conexion con la otra LoRa PI :3\n");
                    break;
                }
            }

            else{

                printf("No se pudo establecer conexion con la Lora\n");
                exit(1);
            }

        }


        int rv = select(STDIN_FILENO + 1, &readfds, NULL, NULL, &tv);
        if (rv > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
            memset(linea_entrada, 0, sizeof(linea_entrada));
            if (fgets(linea_entrada, sizeof(linea_entrada), stdin)) {
                // Eliminar el salto de línea
                size_t len = strlen(linea_entrada);
                if (len > 0 && linea_entrada[len-1] == '\n') {
                    linea_entrada[len-1] = '\0';
                }

                if (strncmp(linea_entrada, "exit", 4) == 0) {
                    printf("Saliendo del programa...\n");
                    break;
                } else if (strncmp(linea_entrada, "send ", 5) == 0) {
                    // Extraer el mensaje
                    char *msg = linea_entrada + 5;
                    int msg_len = strlen(msg);
                    if (msg_len > 0) {
                        // Enviar el mensaje al módulo con ADDRESS=2
                        char cmd[300];
                        snprintf(cmd, sizeof(cmd), "AT+SEND=2,%d,%s", msg_len, msg);
                        enviar_comando_at(fd, cmd);
                        printf("[TX] Mensaje enviado: %s\n", msg);
                    }
                } else {
                    printf("Comando no reconocido: %s\n", linea_entrada);
                    printf("Comandos disponibles:\n");
                    printf("  send <texto>  -> Envía <texto> al ADDRESS 2\n");
                    printf("  exit          -> Salir\n");
                }
            }
        }
    }

    // Cerrar el puerto antes de salir
    close(fd);
    return 0;
}
