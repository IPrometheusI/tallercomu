
/* bibliotecas estándar */
#include <unistd.h>  
#include <stdlib.h>

/* bibliotecas para hilos */
#include <pthread.h>

/* bibliotecas para sockets */
#include <netdb.h> 
#include <netinet/in.h> 
#include <sys/socket.h> 
#include <sys/types.h> 
#include <arpa/inet.h>

/* bibliotecas para cadenas y errores */
#include <errno.h>
#include <stdio.h> 
#include <string.h> 

/* parámetros del servidor */
#define PUERTO_SERVIDOR       8080          /* Puerto del servidor */
#define DIRECCION_SERVIDOR "0.0.0.0"        /* Escuchar en todas las interfaces disponibles */
#define TAMANO_BUFFER        100           /* Tamaño del buffer de mensajes */
#define MAX_CONEXIONES        5             /* Máximo de conexiones pendientes */

/* Códigos de color ANSI para la terminal */
#define COLOR_RESET     "\x1b[0m"
#define COLOR_ROJO      "\x1b[31m"
#define COLOR_VERDE     "\x1b[32m"
#define COLOR_AZUL      "\x1b[34m"
#define COLOR_MAGENTA   "\x1b[35m"
#define COLOR_CYAN      "\x1b[36m"
#define COLOR_BLANCO    "\x1b[37m"
#define NEGRITA         "\x1b[1m"

/* Estructura para argumentos de los hilos */
typedef struct {
    int socket;
    struct sockaddr_in direccion_cliente;
} argumentos_hilo_t;

/* Función para manejar la recepción de mensajes */
void* hilo_recibir(void* arg) {
    int socket_cliente = *((int*)arg);
    char mensaje_recibido[TAMANO_BUFFER];
    int longitud_recibida;
    
    while (1) {
        memset(mensaje_recibido, 0, TAMANO_BUFFER);  // Limpiar buffer
        
        /* Leer mensaje del cliente */
        longitud_recibida = read(socket_cliente, mensaje_recibido, sizeof(mensaje_recibido));
        
        if (longitud_recibida <= 0) {
            if (longitud_recibida < 0) {
                fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: No se puede leer del cliente. %d: %s\n" COLOR_RESET, 
                        errno, strerror(errno));
            } else {
                printf(COLOR_MAGENTA "[SERVIDOR]: Cliente desconectado.\n" COLOR_RESET);
            break;
            }
            break;
        }
        
        printf(COLOR_CYAN NEGRITA "[Termux/iSH]: " COLOR_RESET "%s\n", mensaje_recibido);
    }
    
    /* El hilo ha terminado, cerrar socket y salir */
    close(socket_cliente);
    pthread_exit(NULL);
}

/* Función para manejar el envío de mensajes */
void* hilo_enviar(void* arg) {
    int socket_cliente = *((int*)arg);
    char mensaje_enviar[TAMANO_BUFFER];
    char mensaje_formateado[TAMANO_BUFFER + 50]; // Buffer adicional para el formato
    
    printf(COLOR_MAGENTA "[SERVIDOR]: Puedes escribir mensajes en cualquier momento (escribe 'kick' para desconectar al cliente)\n" COLOR_RESET);
    
    while (1) {

        fgets(mensaje_enviar, TAMANO_BUFFER, stdin);
        mensaje_enviar[strcspn(mensaje_enviar, "\n")] = 0; // Eliminar caracter de nueva línea
        
        /* Condición de salida */
        if (strcmp(mensaje_enviar, "kick") == 0) {
            printf(COLOR_MAGENTA "[SERVIDOR]: Cerrando conexión con el cliente.\n" COLOR_RESET);

            strcpy(mensaje_formateado, "kick");
            snprintf(mensaje_formateado, sizeof(mensaje_formateado), "%s", "kick");
            write(socket_cliente, mensaje_formateado, strlen(mensaje_formateado));
            break;
        }
        
        /* Formatear mensaje para mostrar en la terminal del servidor */
        printf(COLOR_VERDE NEGRITA "[Lockheed]: " COLOR_RESET "%s\n", mensaje_enviar);
        
        /* Preparar mensaje formateado para enviar al cliente */
        snprintf(mensaje_formateado, sizeof(mensaje_formateado), "%s" , mensaje_enviar);
        
        /* Enviar mensaje al cliente */
        if (write(socket_cliente, mensaje_formateado, strlen(mensaje_formateado)) < 0) {
            fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Error al enviar mensaje. %d: %s\n" COLOR_RESET, 
                    errno, strerror(errno));
            break;
        }
    }
    
    /* No cerrar el socket aquí, dejar que el hilo de recepción lo maneje */
    pthread_exit(NULL);
}

/* Función para manejar la conexión del cliente */
void manejar_cliente(int socket_cliente, struct sockaddr_in cliente) {
    pthread_t id_hilo_recibir, id_hilo_enviar;
    int* puntero_socket = malloc(sizeof(int));
    
    if (puntero_socket == NULL) {
        fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Error al asignar memoria.\n" COLOR_RESET);
        close(socket_cliente);
        return;
    }
    
    *puntero_socket = socket_cliente;
    
    printf(COLOR_MAGENTA "[SERVIDOR]: Conexión aceptada desde %s:%d\n" COLOR_RESET, 
           inet_ntoa(cliente.sin_addr), ntohs(cliente.sin_port));
    
    /* Crear hilos para enviar y recibir */
    if (pthread_create(&id_hilo_recibir, NULL, hilo_recibir, puntero_socket) != 0) {
        fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Error al crear hilo de recepción. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        free(puntero_socket);
        close(socket_cliente);
        return;
    }
    
    if (pthread_create(&id_hilo_enviar, NULL, hilo_enviar, puntero_socket) != 0) {
        fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Error al crear hilo de envío. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        free(puntero_socket);
        close(socket_cliente);
        return;
    }
    
    /* Separar hilos para que se limpien automáticamente cuando terminen */
    pthread_detach(id_hilo_recibir);
    pthread_detach(id_hilo_enviar);
}

int main() {
    int socket_servidor, socket_cliente;    /* Descriptores de socket para escucha y conexión */
    unsigned int longitud_direccion;        /* Longitud de la dirección del cliente */
    struct sockaddr_in direccion_servidor, direccion_cliente; 
    
    /* Creación del socket */
    socket_servidor = socket(AF_INET, SOCK_STREAM, 0); 
    if (socket_servidor == -1) { 
        fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Error al crear el socket. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        return -1;
    } 
    printf(COLOR_MAGENTA "[SERVIDOR]: Socket creado correctamente.\n" COLOR_RESET);

    /* Limpiar estructura */
    memset(&direccion_servidor, 0, sizeof(direccion_servidor));

    /* Asignar IP, PUERTO, IPV4 */
    direccion_servidor.sin_family      = AF_INET; 
    direccion_servidor.sin_addr.s_addr = inet_addr(DIRECCION_SERVIDOR); 
    direccion_servidor.sin_port        = htons(PUERTO_SERVIDOR); 

    /* Vincular socket */
    if ((bind(socket_servidor, (struct sockaddr *)&direccion_servidor, sizeof(direccion_servidor))) != 0) { 
        fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Error al vincular el socket. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        close(socket_servidor);
        return -1;
    } 
    printf(COLOR_MAGENTA "[SERVIDOR]: Socket vinculado correctamente al puerto %d\n" COLOR_RESET, PUERTO_SERVIDOR);

    /* Escuchar */
    if ((listen(socket_servidor, MAX_CONEXIONES)) != 0) { 
        fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Error al escuchar en el socket. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        close(socket_servidor);
        return -1;
    } 
    printf(COLOR_MAGENTA "[SERVIDOR]: Escuchando en el puerto %d...\n" COLOR_RESET, PUERTO_SERVIDOR);

    longitud_direccion = sizeof(direccion_cliente); 

    /* Aceptar conexiones */
    while (1) {
        socket_cliente = accept(socket_servidor, (struct sockaddr *)&direccion_cliente, &longitud_direccion); 
        if (socket_cliente < 0) { 
            fprintf(stderr, COLOR_ROJO "[SERVIDOR-error]: Conexión no aceptada. %d: %s\n" COLOR_RESET, 
                    errno, strerror(errno));
            continue;
        } 

        /* Manejar cliente en función separada */
        manejar_cliente(socket_cliente, direccion_cliente);
    }

    /* Nunca se alcanza en esta implementación, pero es buena práctica */
    close(socket_servidor);
    return 0;
}