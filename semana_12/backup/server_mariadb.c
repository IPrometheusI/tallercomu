/*************************************
 * server_mariadb.c - Soporte para múltiples clientes con envío de TIFF
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>      // Para hilos
#include <arpa/inet.h>
#include <mysql/mysql.h>  // Librería MariaDB/MySQL (opcional si usas DB)
#include <ctype.h>        // Para tolower, etc.

#define SERVER_IP       "0.0.0.0"  // Escuchar en todas las interfaces
#define PORT            8080
#define BUFFER_SIZE     4096
#define MAX_CLIENTES    10         // Máximo de clientes simultáneos

/* Datos de acceso a MariaDB (si lo utilizas) */
const char *DB_HOST = "127.0.0.1";// Esta es la ip de la instancia AWS
//const char *DB_HOST = "192.168.16.203";
const char *DB_USER = getenv("DB_USER") ? getenv("DB_USER") : "default_user";
const char *DB_PASS = getenv("DB_PASS") ? getenv("DB_PASS") : "default_pass";
const char *DB_NAME = "tallercomu";

#define Numero_clientes 3

/* Estructura para manejar clientes en hilos */
typedef struct {
    int client_fd;
    struct sockaddr_in client_addr;
} client_info_t;

/* Variables globales que tenías */
int salida = 0;
pthread_t recv_thread[15], send_thread[15];
int client_array[Numero_clientes] = {};
int ocupaciones[Numero_clientes] = {0, 0, 0};
int destinos[Numero_clientes] = {0, 0, 0};

/* --------------------------------------------------------------------------
   1) Funciones de manejo de imagen TIFF:
      convertirImagenABuffer() y mostrarImagenDesdeBuffer() (aunque en un server
      normalmente no abriríamos la imagen con xdg-open). Las dejamos por si
      quieres usarlas localmente, pero lo típico es reenviar a otro cliente.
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

// (Normalmente no usarás esto en el server, pero lo incluyo si quieres probar)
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
        fprintf(stderr, "[convertirImagenABuffer] No se pudo asignar memoria\n");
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
    printf("[convertirImagenABuffer] Se leyeron %ld bytes\n", size);
    *tamano = size;
    return buffer;
}

// Guardar y abrir la imagen localmente (en Ubuntu).
// Útil si quieres que el servidor abra la imagen.
void mostrarImagenDesdeBuffer(const char *nombreSalida,
                              const unsigned char *buffer,
                              long tamano) {
    printf("[mostrarImagenDesdeBuffer] Recibimos %ld bytes\n", tamano);
    printf("[mostrarImagenDesdeBuffer] Primeros 16 bytes:\n");
    imprimirBytesEnHex(buffer, tamano, 16);

    FILE *fp = fopen(nombreSalida, "wb");
    if (!fp) {
        perror("[mostrarImagenDesdeBuffer] Error creando archivo de salida");
        return;
    }
    size_t written = fwrite(buffer, 1, tamano, fp);
    fclose(fp);
    if (written < (size_t)tamano) {
        fprintf(stderr, "No se escribieron todos los bytes en '%s'\n", nombreSalida);
        return;
    }
    printf("[mostrarImagenDesdeBuffer] Archivo '%s' creado (%ld bytes)\n", nombreSalida, tamano);

    char comando[256];
    snprintf(comando, sizeof(comando), "xdg-open %s", nombreSalida);
    system(comando);
}

/* --------------------------------------------------------------------------
   2) Funciones auxiliares para tu chat:
   -------------------------------------------------------------------------- */

// Mostrar quién está conectado
void clientes_conectados() {
    if (ocupaciones[0] != 0) {
        printf("\nCliente A conectado\n");
    }
    if (ocupaciones[1] != 0) {
        printf("Cliente B conectado\n");
    }
    if (ocupaciones[2] != 0) {
        printf("Cliente C conectado\n");
    }
}

// Hilo para recibir mensajes de un cliente (identificado por sockfd)
void *recibir_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];

    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        int bytes_received = recv(sockfd, buffer, BUFFER_SIZE, MSG_DONTWAIT);

        if (bytes_received > 0) {
            // 1) Checar si el mensaje indica que viene un TIFF:
            //    Ejemplo de protocolo: "TIFF_INCOMING X <size> <filename>\n"
            if (strncmp(buffer, "TIFF_INCOMING", 13) == 0) {
                // parsear "TIFF_INCOMING <dest> <size> <filename>"
                char destChar;
                long size;
                char fileName[128];

                // Formato: TIFF_INCOMING %c %ld %127s
                // Ejemplo: TIFF_INCOMING A 14336 1.tiff
                int n = sscanf(buffer, "TIFF_INCOMING %c %ld %127s", &destChar, &size, fileName);
                if (n == 3) {
                    printf("\n=== Se reciben %ld bytes de imagen para destino '%c', archivo: %s\n",
                           size, destChar, fileName);

                    // Reservamos memoria
                    unsigned char *img_buffer = malloc(size);
                    if (!img_buffer) {
                        printf("No hay memoria para %ld bytes\n", size);
                        continue;
                    }

                    long total_recibidos = 0;
                    while (total_recibidos < size) {
                        ssize_t r = recv(sockfd, img_buffer + total_recibidos, size - total_recibidos, 0);
                        if (r <= 0) {
                            printf("Error o desconexión al recibir imagen\n");
                            free(img_buffer);
                            goto fin; // Salimos del hilo
                        }
                        total_recibidos += r;
                    }

                    // Reenviar a la persona de destino
                    // Convertimos 'A' -> index 0, 'B'->1, 'C'->2 (simple ejemplo)
                    int idx = -1;
                    if (destChar == 'A' || destChar == 'a') idx = 0;
                    if (destChar == 'B' || destChar == 'b') idx = 1;
                    if (destChar == 'C' || destChar == 'c') idx = 2;

                    if (idx >= 0 && idx < Numero_clientes && client_array[idx] != 0) {
                        // 1) Primero mandamos la cabecera: "TIFF_INCOMING <size> <filename>\n"
                        //    para que el receptor sepa que vendrán <size> bytes
                        char reenvioHeader[256];
                        snprintf(reenvioHeader, sizeof(reenvioHeader),
                                 "TIFF_INCOMING %ld %s\n", size, fileName);
                        send(client_array[idx], reenvioHeader, strlen(reenvioHeader), 0);

                        // 2) Enviamos los bytes
                        long enviados = 0;
                        while (enviados < size) {
                            ssize_t sret = send(client_array[idx], img_buffer + enviados, size - enviados, 0);
                            if (sret <= 0) {
                                printf("Error re-enviando la imagen a %c\n", destChar);
                                break;
                            }
                            enviados += sret;
                        }
                        printf("Reenvío completado a cliente %c\n", destChar);
                    } else {
                        printf("Destino '%c' inválido o no conectado\n", destChar);
                    }

                    free(img_buffer);
                }
            }
            // 2) Caso normal: Texto
            else {
                // Reenvío de texto al destino
                for (int i = 0; i <= Numero_clientes; i++){
                    if (destinos[i] == sockfd){
                        send(client_array[i], buffer, strlen(buffer), MSG_DONTWAIT);
                        printf("ocupaciones: %d , %d , %d\n", ocupaciones[0], ocupaciones[1], ocupaciones[2]);
                        printf("destinos: %d , %d , %d\n", destinos[0], destinos[1], destinos[2]);
                        break;
                    }
                }
            }

            // Manejo de "exit" para desconectar
            if (strncmp(buffer, "exit", 4) == 0) {
                printf("\nCliente desconectado...\n");
                salida = 1;
                for (int i = 0; i <= Numero_clientes - 1; i++){
                    if (destinos[i] == sockfd){
                        destinos[i] = 0;
                    }
                    if (ocupaciones[i] == sockfd){
                        ocupaciones[i] = 0;
                        client_array[i] = 0;
                    }
                }
                clientes_conectados();
                pthread_cancel(send_thread[sockfd]);
                break;
            }

            // Manejo de "menu"
            if (strncmp(buffer, "menu", 4) == 0) {
                printf("\nCliente vuelve al menu...\n");
                salida = 2;
                for (int i = 0; i <= Numero_clientes - 1; i++){
                    if (destinos[i] == sockfd){
                        destinos[i] = 0;
                    }
                    if (ocupaciones[i] == sockfd){
                        ocupaciones[i] = 0;
                        client_array[i] = 0;
                    }
                }
                printf("ocupaciones: %d , %d , %d\n", ocupaciones[0], ocupaciones[1], ocupaciones[2]);
                printf("destinos: %d , %d , %d\n", destinos[0], destinos[1], destinos[2]);
                pthread_cancel(send_thread[sockfd]);
                break;
            }
        }
    }
fin:
    pthread_exit(NULL);
}

// Hilo para enviar mensajes desde el servidor a los clientes
// (en tu código actual se usa para escribir en consola del servidor y enviar al cliente).
void *enviar_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];
    while (1) {
        printf("Enviar: ");
        fgets(buffer, BUFFER_SIZE, stdin);

        // Ejemplo: "A_Hola" => manda "Hola" al cliente A
        char dest[3] = {buffer[0], buffer[1], '\0'};
        if (strcmp(dest, "A_") == 0) {
            send(client_array[0], buffer + 2, strlen(buffer) - 2, MSG_DONTWAIT);
        }
        else if (strcmp(dest, "B_") == 0) {
            send(client_array[1], buffer + 2, strlen(buffer) - 2, MSG_DONTWAIT);
        }
        else if (strcmp(dest, "C_") == 0) {
            send(client_array[2], buffer + 2, strlen(buffer) - 2, MSG_DONTWAIT);
        }
        else {
            // Difundir a todos
            for (int i = 0; i <= Numero_clientes - 1; i++) {
                if (client_array[i] != 0) {
                    send(client_array[i], buffer, strlen(buffer), MSG_DONTWAIT);
                }
            }
        }

        if (strncmp(buffer, "exit", 4) == 0) {
            printf("Cerrando conexión...\n");
            salida = 1;
            pthread_cancel(recv_thread[sockfd]);
            break;
        }
    }
    pthread_exit(NULL);
}

void iniciar_chat(int sockfd) {
    salida = 0;
    pthread_create(&recv_thread[sockfd], NULL, recibir_mensajes, &sockfd);
    pthread_create(&send_thread[sockfd], NULL, enviar_mensajes, &sockfd);

    pthread_join(recv_thread[sockfd], NULL);
    pthread_join(send_thread[sockfd], NULL);
}

/* Este hilo maneja todo el flujo con un cliente */
void *manejar_cliente(void *arg) {
    client_info_t *client_info = (client_info_t *)arg;
    int client_fd = client_info->client_fd;
    struct sockaddr_in client_addr = client_info->client_addr;
    char buffer[BUFFER_SIZE];

    printf("\nCliente conectado desde %s:%d\n",
           inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
    printf("Enviar: ");

menu:
    salida = 0;
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        ssize_t read_bytes = recv(client_fd, buffer, BUFFER_SIZE - 1, 0);
        if (read_bytes <= 0) {
            printf("Cliente desconectado.\n");
            goto close;
        }

        if (strcasecmp(buffer, "exit") == 0) {
            printf("Cliente solicitó desconexión.\n");
            goto close;
        }

        buffer[read_bytes] = '\0';

        if (strcasecmp(buffer, "1") == 0) {
            goto selection;
        }
    }

selection:
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        ssize_t read_bytes = recv(client_fd, buffer, BUFFER_SIZE - 1, 0);
        if (read_bytes <= 0) {
            printf("Cliente desconectado.\n");
            goto close;
        }

        if (strcasecmp(buffer, "exit") == 0) {
            printf("Cliente solicitó desconexión.\n");
            goto close;
        }

        buffer[read_bytes] = '\0';
        if (strcasecmp(buffer, "A") == 0) {
            if (client_array[0] == 0) {
                client_array[0] = client_fd;
                ocupaciones[0] = client_fd;
                goto destiny;
            }
        }
        if (strcasecmp(buffer, "B") == 0) {
            if (client_array[1] == 0) {
                client_array[1] = client_fd;
                ocupaciones[1] = client_fd;
                goto destiny;
            }
        }
        if (strcasecmp(buffer, "C") == 0) {
            if (client_array[2] == 0) {
                client_array[2] = client_fd;
                ocupaciones[2] = client_fd;
                goto destiny;
            }
        }
    }

destiny:
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        ssize_t read_bytes = recv(client_fd, buffer, BUFFER_SIZE - 1, 0);
        if (read_bytes <= 0) {
            printf("Cliente desconectado.\n");
            goto close;
        }
        if (strcasecmp(buffer, "exit") == 0) {
            printf("Cliente solicitó desconexión.\n");
            goto close;
        }

        buffer[read_bytes] = '\0';
        if (strcasecmp(buffer, "A") == 0) {
            if (destinos[0] == 0) {
                destinos[0] = client_fd;
                goto chat;
            }
        }
        if (strcasecmp(buffer, "B") == 0) {
            if (destinos[1] == 0) {
                destinos[1] = client_fd;
                goto chat;
            }
        }
        if (strcasecmp(buffer, "C") == 0) {
            if (destinos[2] == 0) {
                destinos[2] = client_fd;
                goto chat;
            }
        }
    }

chat:
    clientes_conectados();
    iniciar_chat(client_fd);

    if (salida == 2) {
        printf("\nRegresando al menú...\n");
        goto menu;
    }
    if (salida == 1) {
        printf("\nCerrando conexión con el cliente...\n");
        goto close;
    }

close:
    close(client_fd);
    free(client_info);
    return NULL;
}

int main() {
    int server_fd;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_addr_len = sizeof(client_addr);

    // 1. Crear socket TCP
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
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

    // 5. Aceptar nuevos clientes en bucle
    while (1) {
        int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_addr_len);
        if (client_fd < 0) {
            perror("Error al aceptar la conexión");
            continue;
        }

        // 6. Crear un hilo por cliente
        pthread_t thread_id;
        client_info_t *client_info = malloc(sizeof(client_info_t));
        if (!client_info) {
            perror("Error al asignar memoria para el cliente");
            close(client_fd);
            continue;
        }

        client_info->client_fd = client_fd;
        client_info->client_addr = client_addr;

        if (pthread_create(&thread_id, NULL, manejar_cliente, client_info) != 0) {
            perror("Error al crear el hilo del cliente");
            close(client_fd);
            free(client_info);
            continue;
        }

        pthread_detach(thread_id);
    }

    close(server_fd);
    return 0;
}
