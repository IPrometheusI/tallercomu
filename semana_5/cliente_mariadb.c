/*************************************
 * cliente_mariadb.c - Cliente TCP para MariaDB (mejorado)
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>


#define SERVER_IP   "172.24.75.154"  // IP del servidor
#define SERVER_PORT 8080
#define BUFFER_SIZE 4096  // Aumentado para manejar respuestas largas
#define COLUMN_WIDTH 20    // Tamaño fijo de columna para formatear salida

int sockfd;
int salida = 0;
pthread_t recv_thread, send_thread;

// Hilo para recibir mensajes del servidor
void *recibir_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        int bytes_received = recv(sockfd, buffer, BUFFER_SIZE, MSG_DONTWAIT);
        if (bytes_received > 0) {
            printf("\nRecibido: %s", buffer);
            printf("Enviar: ");
            fflush(stdout);
        }
        if (strncmp(buffer, "exit", 4) == 0) {
            printf("\nServidor desconectado. Cerrando conexión\n");
            salida = 1;
            pthread_cancel(send_thread);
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
        fgets(buffer, BUFFER_SIZE, stdin);
        send(sockfd, buffer, strlen(buffer), MSG_DONTWAIT);
        if (strncmp(buffer, "exit", 4) == 0) {
            printf("Cerrando conexión...\n");
            salida = 1;
            pthread_cancel(recv_thread);
            break;
        }
        if (strncmp(buffer, "menu", 4) == 0) {
            printf("Volviendo a menu...\n");
            salida = 2;
            pthread_cancel(recv_thread);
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
    
    //pthread_cancel(recv_thread);
    //pthread_cancel(send_thread);
    pthread_join(recv_thread, NULL);
    pthread_join(send_thread, NULL);
    
    //pthread_detach(recv_thread);
    //pthread_detach(send_thread);
}



int main() {

    struct sockaddr_in server_addr;
    char buffer[BUFFER_SIZE];
    pthread_t recv_thread, send_thread;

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
    //printf("Escribe una consulta SQL o 'exit' para terminar.\n");
    
menu:
        
    //Imprimir menu
    while (1){
            
        //Leer comando desde stdin 
        printf("Escriba 1 para habilitar Chat o 2 para acceder a MariaDB\n");
        printf(">");
        fflush(stdout);
            
        if (!fgets(buffer, BUFFER_SIZE, stdin)) {
            break;
        }
        // Quitar salto de línea
        buffer[strcspn(buffer, "\n")] = '\0';

        // Comando de salida
        if (strcasecmp(buffer, "exit") == 0) {
            // Enviar consulta al servidor
            if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
                perror("Error al enviar datos");
                break;
            }
            goto finish;
        }
        // Comando de chat 
        if (strcasecmp(buffer, "1") == 0) {
            // Enviar confirmacion para habilitar chat
            if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
                perror("Error al enviar datos");
                break;
            }
            goto chat;
        }
        // Comando de MYSQL
        if (strcasecmp(buffer, "2") == 0) {
            // Enviar confirmacion para habilitar SQL
            if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
                perror("Error al enviar datos");
                break;
            }
            goto SQL;
        }
        
    }
      
SQL:
    
    while (1) {
        // Leer comando desde stdin
        printf("MariaDB> ");
        fflush(stdout);

        if (!fgets(buffer, BUFFER_SIZE, stdin)) {
            break;
        }

        // Quitar salto de línea
        buffer[strcspn(buffer, "\n")] = '\0';

        // Comando de salida
        if (strcasecmp(buffer, "exit") == 0) {
            // Enviar consulta al servidor
            if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
                perror("Error al enviar datos");
                break;
            }
            goto finish;
        }
        
        // Comando de vuelta al menu
        if (strcasecmp(buffer, "menu") == 0) {
            if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
                perror("Error al enviar datos");
                break;
            }
            goto menu;
        }

        // Enviar consulta al servidor
        if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
            perror("Error al enviar datos");
            break;
        }

        // Recibir y procesar respuesta del servidor
        printf("Respuesta:\n");
        
        // Buffer para almacenar la respuesta completa
        char response[BUFFER_SIZE * 4] = {0};
        size_t total_bytes = 0;
        
        // Recibir datos hasta que no haya más o se llene el buffer
        fd_set readfds;
        struct timeval tv;
        int max_retries = 5;
        int retries = 0;
        
        while (retries < max_retries) {
            FD_ZERO(&readfds);
            FD_SET(sockfd, &readfds);
            
            // Configurar timeout (0.5 segundos)
            tv.tv_sec = 0;
            tv.tv_usec = 500000;
            
            int activity = select(sockfd + 1, &readfds, NULL, NULL, &tv);
            
            if (activity < 0) {
                perror("Error en select");
                break;
            }
            
            if (activity == 0) {
                // Timeout ocurrió, incrementar conteo de reintentos
                retries++;
                continue;
            }
            
            if (FD_ISSET(sockfd, &readfds)) {
                memset(buffer, 0, BUFFER_SIZE);
                ssize_t recv_bytes = recv(sockfd, buffer, BUFFER_SIZE - 1, 0);
                
                if (recv_bytes <= 0) {
                    break;  // No hay más datos o error
                }
                
                // Añadir los datos recibidos al buffer de respuesta completa
                if (total_bytes + recv_bytes < sizeof(response) - 1) {
                    memcpy(response + total_bytes, buffer, recv_bytes);
                    total_bytes += recv_bytes;
                    response[total_bytes] = '\0';
                }
                
                // Si hay datos disponibles inmediatamente, reiniciar contador de reintentos
                retries = 0;
            }
        }
        
        // Procesar y mostrar respuesta formateada
        if (total_bytes > 0) {
            // Comprobar si la respuesta contiene datos tabulares
            if (strstr(response, "\t")) {
                // Dividir la respuesta en líneas
                char *line_context = NULL;
                char *line = strtok_r(response, "\n", &line_context);
                
                while (line != NULL) {
                    char *col_context = NULL;
                    char *col = strtok_r(line, "\t", &col_context);
                    
                    // Imprimir cada columna con alineación
                    while (col != NULL) {
                        // Determinar la longitud real del texto (sin caracteres de control)
                        int visible_len = 0;
                        for (const char *c = col; *c != '\0'; c++) {
                            if (*c >= 32) {  // Caracteres imprimibles
                                visible_len++;
                            }
                        }
                        
                        // Imprimir la columna con ancho fijo y alineación izquierda
                        printf("%-*s", COLUMN_WIDTH, col);
                        
                        // Obtener la siguiente columna
                        col = strtok_r(NULL, "\t", &col_context);
                    }
                    printf("\n");
                    
                    // Obtener la siguiente línea
                    line = strtok_r(NULL, "\n", &line_context);
                }
            } else {
                // Respuesta no tabular, mostrar tal cual
                printf("%s\n", response);
            }
        }
    }
    
    
chat:
    
    
    iniciar_chat(sockfd);
    
    if (salida == 1){
        salida = 0;
        goto finish;
    } 
    if (salida == 2){
        salida = 0;
        goto menu;
    }
    
    
finish:

    close(sockfd);
    return 0;
}
