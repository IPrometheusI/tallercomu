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
const char *DB_USER = getenv("DB_USER") ? getenv("DB_USER") : "default_user";
const char *DB_PASS = getenv("DB_PASS") ? getenv("DB_PASS") : "default_pass";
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

// Hilo para recibir mensajes del servidor
void *recibir_mensajes(void *arg) {
    int sockfd = *(int *)arg;
    char buffer[BUFFER_SIZE];
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        int bytes_received = recv(sockfd, buffer, BUFFER_SIZE, MSG_DONTWAIT);
        if (bytes_received > 0) {
            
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
                printf("\nRecibido desde cliente %d: %s", sockfd, buffer);
                printf("Enviar: ");
                fflush(stdout);
            }
        }
        if (strncmp(buffer, "exit", 4) == 0) {
            printf("\nCliente desconectado...\n");
            salida = 1;
            //printf("cliente_array: %d , %d , %d \n", client_array[0], client_array[1], client_array[2]);
            for (int i = 0; i <= Numero_clientes - 1; i++){ 
      
                if (ocupaciones[i] == sockfd){
                    ocupaciones[i] = 0;
                    client_array[i] = 0;
                }
            }
            pthread_cancel(send_thread[sockfd - 3]);
            break;
        }
        if (strncmp(buffer, "menu", 4) == 0) {
            printf("\nCliente vuelve al menu...\n");
            salida = 2;
            pthread_cancel(send_thread[sockfd - 3]);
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
            pthread_cancel(recv_thread[sockfd - 3]);
            break;
        }
    }
    pthread_exit(NULL);
}



/* Función para ejecutar consultas en MariaDB */
void ejecutar_consulta(MYSQL *conn, int client_fd, const char *consulta) {
    if (mysql_query(conn, consulta)) {
        char error_msg[BUFFER_SIZE];
        snprintf(error_msg, BUFFER_SIZE, "ERROR: %s\n", mysql_error(conn));
        send(client_fd, error_msg, strlen(error_msg), 0);
        return;
    }

    MYSQL_RES *res = mysql_store_result(conn);
    if (res) {
        // Es una consulta SELECT: enviar nombres de columnas
        int num_fields = mysql_num_fields(res);
        MYSQL_FIELD *fields = mysql_fetch_fields(res);
        char row_buffer[BUFFER_SIZE] = "";

        // Enviar nombres de columnas
        for (int i = 0; i < num_fields; i++) {
            strcat(row_buffer, fields[i].name);
            strcat(row_buffer, "\t");
        }
        strcat(row_buffer, "\n");
        send(client_fd, row_buffer, strlen(row_buffer), 0);

        // Enviar filas de la consulta
        MYSQL_ROW row;
        while ((row = mysql_fetch_row(res))) {
            memset(row_buffer, 0, BUFFER_SIZE);
            for (int i = 0; i < num_fields; i++) {
                strcat(row_buffer, row[i] ? row[i] : "NULL");
                strcat(row_buffer, "\t");
            }
            strcat(row_buffer, "\n");
            send(client_fd, row_buffer, strlen(row_buffer), 0);
        }
        mysql_free_result(res);
    } else {
        // Para INSERT, UPDATE, DELETE, etc.
        char msg[BUFFER_SIZE];
        snprintf(msg, BUFFER_SIZE, "OK, Filas afectadas: %ld\n", (long)mysql_affected_rows(conn));
        send(client_fd, msg, strlen(msg), 0);
    }
}


void iniciar_chat(int sockfd) {
    
    salida = 0;
    pthread_create(&recv_thread[sockfd - 3], NULL, recibir_mensajes, &sockfd);
    pthread_create(&send_thread[sockfd - 3], NULL, enviar_mensajes, &sockfd);
    
    //pthread_cancel(recv_thread);
    //pthread_cancel(send_thread);
    
    pthread_join(recv_thread[sockfd - 3], NULL);
    pthread_join(send_thread[sockfd - 3], NULL);
    
    //pthread_detach(recv_thread);
    //pthread_detach(send_thread);
    
    

}



void *manejar_cliente(void *arg) {
    pthread_t recv_thread, send_thread;
    client_info_t *client_info = (client_info_t *)arg;
    int client_fd = client_info->client_fd;
    struct sockaddr_in client_addr = client_info->client_addr;
    char buffer[BUFFER_SIZE];

    printf("\nCliente conectado desde %s:%d\n", inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
    printf("Enviar: ");
    
    //Configurar banderas de conexión individuales
    
    /*if (ocupaciones[(client_fd - 4) % 3] == 0){
        client_array[(client_fd - 4) % 3] = client_fd;
        ocupaciones[(client_fd - 4) % 3] = client_fd;
        
    }*/
    if (ocupaciones[0] == 0){
        client_array[0] = client_fd;
        ocupaciones[0] = client_fd;
        
    }else if (ocupaciones[1] == 0){
        client_array[1] = client_fd;
        ocupaciones[1] = client_fd;
      
    }else if (ocupaciones[2] == 0){
        client_array[2] = client_fd;
        ocupaciones[2] = client_fd;
        
    }
  
    //printf("cliente_array: %d , %d , %d\n", client_array[0], client_array[1], client_array[2]);
    //printf("ocupaciones: %d , %d , %d\n", ocupaciones[0], ocupaciones[1], ocupaciones[2]);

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
            goto chat;
        }
        
        if (strcasecmp(buffer, "2") == 0) {
            goto SQL;
        }
    }


SQL:

    // 🔴 CADA CLIENTE TIENE SU PROPIA CONEXIÓN A LA BD 🔴
    MYSQL *conn = mysql_init(NULL);
    if (!conn || !mysql_real_connect(conn, DB_HOST, DB_USER, DB_PASS, DB_NAME, 0, NULL, 0)) {
        fprintf(stderr, "Error de conexión a BD: %s\n", mysql_error(conn));
        const char *errorMsg = "ERROR: No se pudo conectar a la BD\n";
        send(client_fd, errorMsg, strlen(errorMsg), 0);
        close(client_fd);
        free(client_info);
        return NULL;
    }

    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        ssize_t read_bytes = recv(client_fd, buffer, BUFFER_SIZE - 1, 0);
        if (read_bytes <= 0) {
            printf("Cliente desconectado.\n");
            break;
        }

        buffer[read_bytes] = '\0';
        printf("Consulta recibida: %s\n", buffer);

        // Si el cliente envía "exit", se desconecta
        if (strcasecmp(buffer, "exit") == 0) {
            printf("Cliente solicitó desconexión.\n");
            goto close;
        }
        
        if (strcasecmp(buffer, "menu") == 0) {
            
            goto menu;
        }

        // Ejecutar la consulta usando la conexión privada del cliente
        ejecutar_consulta(conn, client_fd, buffer);
    }

    

chat:
    printf("\nModo de chat activado para el cliente %d\n", client_fd);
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
    mysql_close(conn);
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
