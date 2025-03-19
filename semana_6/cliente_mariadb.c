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

    pthread_join(recv_thread, NULL);
    pthread_join(send_thread, NULL);
    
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
        printf("-- Escriba 1 para habilitar chat\n");
        printf("> ");
        fflush(stdout);
            
        if (!fgets(buffer, BUFFER_SIZE, stdin)) {
            break;
        }
        // Quitar salto de línea
        buffer[strcspn(buffer, "\n")] = '\0';

        // Comando de salida
        if (strcasecmp(buffer, "exit") == 0) {
            send(sockfd, buffer, strlen(buffer), 0);
            goto finish;
        }
        // Comando de chat 
        if (strcasecmp(buffer, "1") == 0) {
            send(sockfd, buffer, strlen(buffer), 0);
            goto selection;
        }
    }
    
    
selection: 
     
    while (1){
            
        //Leer comando desde stdin 
        printf("Elija el ID de su cliente:\n");
        printf("A\n");
        printf("B\n");
        printf("C\n");
        printf("> ");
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
        if ((strcasecmp(buffer, "A") == 0) || (strcasecmp(buffer, "B") == 0) || (strcasecmp(buffer, "C") == 0)) {
            // Enviar confirmacion para habilitar chat
            if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
                perror("Error al enviar datos");
                break;
            }
            goto destiny;
        }
        
    }


destiny:

    while (1){
            
        //Leer comando desde stdin 
        printf("Elija el destino de sus mensajes:\n");
        printf("A\n");
        printf("B\n");
        printf("C\n");
        printf("> ");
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
        if ((strcasecmp(buffer, "A") == 0) || (strcasecmp(buffer, "B") == 0) || (strcasecmp(buffer, "C") == 0)) {
            // Enviar confirmacion para habilitar chat
            if (send(sockfd, buffer, strlen(buffer), 0) < 0) {
                perror("Error al enviar datos");
                break;
            }
            goto chat;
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
