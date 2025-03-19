/*************************************
 * server_mariadb.c - Soporte para múltiples clientes con MariaDB
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>      // Para hilos
#include <arpa/inet.h>
#include <mysql/mysql.h>  // Librería MariaDB/MySQL

#define SERVER_IP       "0.0.0.0"  // Escuchar en todas las interfaces
#define PORT            8080
#define BUFFER_SIZE     4096
#define MAX_CLIENTES    10        // Máximo de clientes simultáneos

/* Datos de acceso a MariaDB */
const char *DB_HOST = "172.24.75.154";
const char *DB_USER = "yerbisvm";
const char *DB_PASS = "covid";
const char *DB_NAME = "tallercomu";


#define Numero_clientes 3

/* Estructura para manejar clientes en hilos */
typedef struct {
    int client_fd;
    struct sockaddr_in client_addr;
} client_info_t;

int salida = 0;
pthread_t recv_thread[15], send_thread[15];
int client_array[Numero_clientes] = {};
int ocupaciones[Numero_clientes] = {0, 0, 0};
int destinos[Numero_clientes] = {0, 0, 0};


//Funcion para saber los clientes conectados
void clientes_conectados(){
    if (ocupaciones[0] != 0){
        printf("\nCliente A conectado\n");  
    }
    if (ocupaciones[1] != 0){
        printf("Cliente B conectado\n");  
    }
    if (ocupaciones[2] != 0){
        printf("Cliente C conectado\n"); 
    }
}


// Hilo para recibir mensajes del servidor
void *recibir_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        int bytes_received = recv(sockfd, buffer, BUFFER_SIZE, MSG_DONTWAIT);
        if (bytes_received > 0) {
   
            for (int i = 0; i <= Numero_clientes ; i++){
                if (destinos[i] == sockfd){
                    send(client_array[i], buffer, strlen(buffer), MSG_DONTWAIT); 
                    printf("ocupaciones: %d , %d , %d\n", ocupaciones[0], ocupaciones[1], ocupaciones[2]);
                    printf("destinos: %d , %d , %d\n", destinos[0], destinos[1], destinos[2]);
                    break;
                }
            }
        }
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
    pthread_exit(NULL);
}


// Hilo para enviar mensajes al servidor
void *enviar_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];
    while (1) {
        printf("Enviar: ");
        fgets(buffer, BUFFER_SIZE, stdin);
        
        char dest[3] = {buffer[0], buffer[1], '\0'};
            if (strcmp(dest, "A_") == 0){
                send(client_array[0], buffer + 2, strlen(buffer), MSG_DONTWAIT);  
            }
            else if (strcmp(dest, "B_") == 0){
            
                send(client_array[1], buffer + 2, strlen(buffer), MSG_DONTWAIT);  
            }
            else if (strcmp(dest, "C_") == 0){
            
                send(client_array[2], buffer + 2, strlen(buffer), MSG_DONTWAIT);  
            }
            else {
                for (int i = 0; i<=Numero_clientes - 1; i++){
                    if (client_array[i] != 0){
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

void *manejar_cliente(void *arg) {
    pthread_t recv_thread, send_thread;
    client_info_t *client_info = (client_info_t *)arg;
    int client_fd = client_info->client_fd;
    struct sockaddr_in client_addr = client_info->client_addr;
    char buffer[BUFFER_SIZE];

    printf("\nCliente conectado desde %s:%d\n", inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
    printf("Enviar: ");
   
   
menu:
  
    salida = 0;
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        ssize_t read_bytes = recv(client_fd, buffer, BUFFER_SIZE - 1, 0);
        if (read_bytes <= 0) {
            printf("Cliente desconectado.\n");
            break;
        }
        
        // Si el cliente envía "exit", se desconecta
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
            break;
        }
        
        // Si el cliente envía "exit", se desconecta
        if (strcasecmp(buffer, "exit") == 0) {
            printf("Cliente solicitó desconexión.\n");
            goto close;
        }
        
        buffer[read_bytes] = '\0';
        if (strcasecmp(buffer, "A") == 0) {
            
            if (client_array[0] == 0){
                client_array[0] = client_fd;
                ocupaciones[0] = client_fd;
                goto destiny;
            }
        }
        if (strcasecmp(buffer, "B") == 0) {
            if (client_array[1] == 0){
                client_array[1] = client_fd;
                ocupaciones[1] = client_fd;
                goto destiny;
            }
        }
        if (strcasecmp(buffer, "C") == 0) {
            if (client_array[2] == 0){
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
            break;
        }
        
        // Si el cliente envía "exit", se desconecta
        if (strcasecmp(buffer, "exit") == 0) {
            printf("Cliente solicitó desconexión.\n");
            goto close;
        }
        
        buffer[read_bytes] = '\0';
        if (strcasecmp(buffer, "A") == 0) {
            
            if (destinos[0] == 0){
                destinos[0] = client_fd; //Destino de mensajes: A
                goto chat;
            }
        }
        if (strcasecmp(buffer, "B") == 0) {
            if (destinos[1] == 0){
                destinos[1] = client_fd; //Destino de mensajes: B
                goto chat;
            }
        }
        if (strcasecmp(buffer, "C") == 0) {
            if (destinos[2] == 0){
                destinos[2] = client_fd; //Destino de mensajes: C
                goto chat;
            }
        }
    }


chat:
    clientes_conectados();
    iniciar_chat(client_fd);
  
    // Revisar `salida` y actuar en consecuencia
    if (salida == 2) {
        printf("\nRegresando al menú...\n");
        goto menu;
    }
    if (salida == 1) {
        printf("\nCerrando conexión con el cliente...\n");
        goto close;
    }

 
close:

    // 🔴 CERRAR CONEXIÓN SOLO PARA ESTE CLIENTE 🔴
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

    while (1) {
        int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_addr_len);
        if (client_fd < 0) {
            perror("Error al aceptar la conexión");
            continue;
        }

        // 5. Crear un nuevo hilo para manejar al cliente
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
