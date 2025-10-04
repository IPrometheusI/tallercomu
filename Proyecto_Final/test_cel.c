/*************************************
 * cliente_mariadb.c - Cliente TCP para chat y envío de TIFF
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <ctype.h>

#define SERVER_IP   (getenv("SERVER_IP") ? getenv("SERVER_IP") : "localhost")  // IP del servidor
//#define SERVER_IP   "192.168.16.203"  // IP del servidor
#define SERVER_PORT 8080
#define BUFFER_SIZE 4096
#define COLUMN_WIDTH 20

int sockfd;
int salida = 0;
pthread_t recv_thread, send_thread;
char destination[BUFFER_SIZE];

/* --------------------------------------------------------------------------
   1) Funciones de manejo de imagen TIFF en el CLIENTE
   -------------------------------------------------------------------------- */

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

// Leer la imagen de disco a un buffer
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
    printf("[convertirImagenABuffer] El tamaño del archivo es: %ld bytes\n", size);

    unsigned char *buffer = (unsigned char *)malloc(size);
    if (!buffer) {
        fprintf(stderr, "[convertirImagenABuffer] No hay memoria para %ld bytes\n", size);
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
    printf("[convertirImagenABuffer] Se leyeron %ld bytes\n", size);
    imprimirBytesEnHex(buffer, size, 16);

    *tamano = size;
    return buffer;
}

// Guardar y mostrar la imagen en Ubuntu
void mostrarImagenDesdeBuffer(const char *nombreSalida,
                              const unsigned char *buffer,
                              long tamano) {

    printf("[mostrarImagenDesdeBuffer] Recibimos %ld bytes\n", tamano);
    char rutaComando[] = "~/storage/downloads";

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

    //Copia del archivo en storage
    char comando_cp[512];
    snprintf(comando_cp, sizeof(comando_cp), "cp %s %s", nombreSalida, rutaComando);
    system(comando_cp);

    // Abrir con visor del sistema
    char comando[256];
    snprintf(comando, sizeof(comando), "termux-open \"/storage/emulated/0/Download/%s\"", nombreSalida);
    system(comando);
}

// --------------------------------------------------------------------------
//   2) Lógica de chat + envío de TIFF
// -------------------------------------------------------------------------- 

// Hilo para recibir mensajes del servidor
void *recibir_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];

    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        int bytes_received = recv(sockfd, buffer, BUFFER_SIZE, MSG_DONTWAIT);
        if (bytes_received > 0) {
            // 1) Revisar si es cabecera TIFF_INCOMING
            //    Formato: "TIFF_INCOMING <size> <filename>\n"
            if (strncmp(buffer, "IMG_INCOMING ", 13) == 0) {
                long size;
                char fileName[128];
                int n = sscanf(buffer, "IMG_INCOMING %s %ld", fileName, &size);
                if (n == 2) {
                    printf("\nEl servidor indica que vienen %ld bytes de TIFF (%s)\n", size, fileName);
                    unsigned char *img_buffer = malloc(size);
                    if (!img_buffer) {
                        printf("No hay memoria para %ld bytes\n", size);
                        continue;
                    }

                    long recibidos = 0;
                    while (recibidos < size) {
                        ssize_t r = recv(sockfd, img_buffer + recibidos, size - recibidos, 0);
                        if (r <= 0) {
                            printf("Error al recibir la imagen\n");
                            free(img_buffer);
                            break;
                        }
                        recibidos += r;
                    }
                    if (recibidos == size) {
                        // Reconstruir
                        char nombreSalida[256];
                        snprintf(nombreSalida, sizeof(nombreSalida), "recibida_%s", fileName);
                        mostrarImagenDesdeBuffer(nombreSalida, img_buffer, size);
                    }
                    free(img_buffer);
                }
                printf("Enviar: ");
                fflush(stdout);
                continue;
            }

            // 2) Mensaje normal (texto)
            printf("\nRecibido: %s\n", buffer + 1);
            printf("Enviar: ");
            fflush(stdout);
        }

        // Manejo de desconexión
        if (strncmp(buffer, "FAIL_COMM", 4) == 0) {
            printf("\nServidor desconectado. Cerrando conexión\n");
            salida = 1;
            pthread_kill(send_thread, SIGKILL);
            break;
        }
    }
    pthread_exit(NULL);
}

// Hilo para enviar mensajes al servidor
void *enviar_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];

    while (salida == 0) {
        printf("Enviar: ");
        if (!fgets(buffer, BUFFER_SIZE, stdin)) {
            // EOF
            break;
        }

        // 1) Comando "send_tiff <dest> <archivo>"
        //    Ej: "send_tiff A 1.tiff"
        if (strncmp(buffer, "send_img", 8) == 0) {
            buffer[strcspn(buffer, "\n")] = '\0'; // quitar \n
            char dest = destination[0];
            char archivo[128];
            // parse: send_tiff <dest> <archivo>
            // Por ejemplo: "send_tiff A 1.tiff"
            int n = sscanf(buffer, "send_img %127s",  archivo);
            if (n == 1) {
                // Leer la imagen local
                long tamano = 0;
                unsigned char *img_buffer = convertirImagenABuffer(archivo, &tamano);
                if (!img_buffer) {
                    printf("No se pudo leer el archivo %s\n", archivo);
                    continue;
                }
                // Enviar cabecera: "TIFF_INCOMING <dest> <size> <filename>\n"
                char header[256];
                snprintf(header, sizeof(header),
                         "IMG_INCOMING %c %ld %s\n", dest, tamano, archivo);

                send(sockfd, header, strlen(header), 0);

                // Enviar bytes
                long enviados = 0;
                while (enviados < tamano) {
		    usleep(300000);
                    ssize_t sret = send(sockfd, img_buffer + enviados, tamano - enviados, 0);
                    if (sret <= 0) {
                        printf("Error enviando la imagen\n");
                        break;
                    }
                    enviados += sret;
                }
                free(img_buffer);
                printf("Imagen '%s' enviada (%ld bytes) con destino %s\n", archivo, enviados, destination);
                continue;
            } else {
                printf("Uso: send_tiff <dest> <archivo>\n");
                continue;
	            }
        }

        // 2) Mensaje normal
	char sending_msg[2*BUFFER_SIZE];
	snprintf(sending_msg, sizeof(sending_msg), "%s%s", destination, buffer);
	//printf("sending_msg: %s\n", sending_msg);
        send(sockfd, sending_msg, strlen(buffer), MSG_DONTWAIT);

        // 3) Chequear 'exit'
        if (strncmp(buffer, "exit", 4) == 0) {
            printf("Cerrando conexión...\n");
            salida = 1;
            pthread_kill(recv_thread, SIGKILL);
            break;
        }
        if (strncmp(buffer, "menu", 4) == 0) {
            printf("Volviendo al menú...\n");
            salida = 2;
            pthread_kill(recv_thread, SIGKILL);
            break;
        }
    }
    pthread_exit(NULL);
}

// Función para manejar el chat
void iniciar_chat(int sockfd) {
    salida = 0;
    pthread_create(&recv_thread, NULL, recibir_mensajes, &sockfd);
    pthread_create(&send_thread, NULL, enviar_mensajes, &sockfd);

    pthread_join(recv_thread, NULL);
    pthread_join(send_thread, NULL);
}

int main() {
    struct sockaddr_in server_addr;
    char buffer[BUFFER_SIZE];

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
    if (connect(sockfd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("Error al conectar con el servidor");
        close(sockfd);
        return 1;
    }

    printf("Conectado al servidor en %s:%d\n", SERVER_IP, SERVER_PORT);
/*
menu:
    while (1) {
        printf("-- Escriba 1 para habilitar chat\n");
        printf("> ");
        fflush(stdout);

        if (!fgets(buffer, BUFFER_SIZE, stdin)) {
            break;
        }
        buffer[strcspn(buffer, "\n")] = '\0';

        if (strcasecmp(buffer, "exit") == 0) {
            send(sockfd, buffer, strlen(buffer), 0);
            goto finish;
        }
        if (strcasecmp(buffer, "1") == 0) {
            send(sockfd, buffer, strlen(buffer), 0);
            goto selection;
        }
    }

selection:
    while (1) {
        printf("Elija el ID de su cliente:\nA\nB\nC\n> ");
        fflush(stdout);

        if (!fgets(buffer, BUFFER_SIZE, stdin)) {
            break;
        }
        buffer[strcspn(buffer, "\n")] = '\0';

        if (strcasecmp(buffer, "exit") == 0) {
            send(sockfd, buffer, strlen(buffer), 0);
            goto finish;
        }
        if ((strcasecmp(buffer, "A") == 0) ||
            (strcasecmp(buffer, "B") == 0) ||
            (strcasecmp(buffer, "C") == 0)) {
            send(sockfd, buffer, strlen(buffer), 0);
            goto destiny;
        }
    }
*/
destiny:
    while (1) {
        printf("\nElija el destino de sus mensajes:\nA\nB\nC\n> ");
        fflush(stdout);

        if (!fgets(buffer, BUFFER_SIZE, stdin)) {
            break;
        }
        buffer[strcspn(buffer, "\n")] = '\0';

        if (strcasecmp(buffer, "exit") == 0) {
            send(sockfd, buffer, strlen(buffer), 0);
            goto finish;
        }
        if ((strcasecmp(buffer, "A") == 0) ||
            (strcasecmp(buffer, "B") == 0) ||
            (strcasecmp(buffer, "C") == 0)) {
            strcpy(destination, buffer);
            goto chat;
        }
    }
chat:
    iniciar_chat(sockfd);

    if (salida == 1) {
        salida = 0;
        goto finish;
    }
    if (salida == 2) {
        salida = 0;
        goto finish;
    }

finish:
    close(sockfd);
    return 0;
}
