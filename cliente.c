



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

/* parámetros del cliente */
#define PUERTO_SERVIDOR       8080          /* Puerto del servidor */
#define DIRECCION_SERVIDOR "172.20.10.1"      /* Dirección IP del servidor (localhost) */
#define TAMANO_BUFFER        100           /* Tamaño del buffer de mensajes */

/* Códigos de color ANSI para la terminal */
#define COLOR_RESET     "\x1b[0m"
#define COLOR_ROJO      "\x1b[31m"
#define COLOR_VERDE     "\x1b[32m"
#define COLOR_AMARILLO  "\x1b[33m"
#define COLOR_AZUL      "\x1b[34m"
#define COLOR_MAGENTA   "\x1b[35m"
#define COLOR_CYAN      "\x1b[36m"
#define COLOR_BLANCO    "\x1b[37m"
#define NEGRITA         "\x1b[1m"

/* Bandera para indicar cuándo salir del programa */
pthread_t id_hilo_recibir, id_hilo_enviar;  // <-- Definición real

int bandera_salida = 0; // No uses extern aquí tampoco


/* Función para manejar la recepción de mensajes */
void* hilo_recibir(void* arg) {
    int socket_servidor = *((int*)arg);
    char mensaje_recibido[TAMANO_BUFFER];
    int longitud_recibida;
    
    while (!bandera_salida) {
        memset(mensaje_recibido, 0, TAMANO_BUFFER);  // Limpiar buffer

        /* Leer mensaje del servidor */
        longitud_recibida = read(socket_servidor, mensaje_recibido, sizeof(mensaje_recibido));

        if (longitud_recibida > 0 && strcmp(mensaje_recibido, "kick") == 0) {
            printf(COLOR_ROJO NEGRITA "⚠️ Has sido Baneado por el administrador 😭\n" COLOR_RESET);
            bandera_salida = 1;

            // Forzamos al hilo de envío a morir de inmediato
            pthread_cancel(id_hilo_enviar);

            break;
        }
        
        if (longitud_recibida <= 0) {
            if (longitud_recibida < 0) {
                fprintf(stderr, COLOR_ROJO "[CLIENTE-error]: No se puede leer del servidor. %d: %s\n" COLOR_RESET, 
                        errno, strerror(errno));
            } else {
                printf(COLOR_MAGENTA "[CLIENTE]: Servidor desconectado.\n" COLOR_RESET);
                bandera_salida = 1;
                pthread_exit(NULL);
                break;
            }
            bandera_salida = 1;  // Señalar al hilo de envío que salga
            break;
        }
        
        /* Formato de mensaje recibido del servidor */
        printf(COLOR_VERDE NEGRITA "[Lockheed]: " COLOR_RESET "%s\n", mensaje_recibido);
    }
    
    pthread_exit(NULL);
}

/* Función para manejar el envío de mensajes */
void* hilo_enviar(void* arg) {
    int socket_servidor = *((int*)arg);
    char mensaje_enviar[TAMANO_BUFFER];
    char mensaje_formateado[TAMANO_BUFFER + 50]; // Buffer adicional para el formato
    printf(COLOR_MAGENTA "[CLIENTE]: Puedes escribir mensajes en cualquier momento (escribe 'salir' para cerrar)\n" COLOR_RESET);


    while (!bandera_salida) {
        fgets(mensaje_enviar, TAMANO_BUFFER, stdin);
        mensaje_enviar[strcspn(mensaje_enviar, "\n")] = 0; // Eliminar caracter de nueva línea
        
        /* Condición de salida */
        if (strcmp(mensaje_enviar, "salir") == 0) {
            printf(COLOR_MAGENTA "[CLIENTE]: Saliendo...\n" COLOR_RESET);
            bandera_salida = 1;
            break;

        }
        
        /* Formatear mensaje para mostrar en la terminal del cliente */
        printf(COLOR_CYAN NEGRITA "[Termux/iSH]: " COLOR_RESET "%s\n", mensaje_enviar);
        
        /* Preparar mensaje formateado para enviar al servidor */
        snprintf(mensaje_formateado, sizeof(mensaje_formateado), 
                 "%s", mensaje_enviar);
        
        /* Enviar mensaje al servidor */
        if (write(socket_servidor, mensaje_formateado, strlen(mensaje_formateado)) < 0) {
            fprintf(stderr, COLOR_ROJO "[CLIENTE-error]: Error al enviar mensaje. %d: %s\n" COLOR_RESET, 
                    errno, strerror(errno));
            bandera_salida = 1;
            break;
        }
    }
    
    pthread_exit(NULL);
}

int main() {
    int socket_cliente;
    struct sockaddr_in direccion_servidor;
    

    /* Creación del socket */
    socket_cliente = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_cliente == -1) {
        fprintf(stderr, COLOR_ROJO "[CLIENTE-error]: Error al crear el socket. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        return -1;
    }
    printf(COLOR_MAGENTA "[CLIENTE]: Socket creado correctamente.\n" COLOR_RESET);

    /* Limpiar estructura */
    memset(&direccion_servidor, 0, sizeof(direccion_servidor));

    /* Asignar IP, PUERTO */
    direccion_servidor.sin_family = AF_INET;
    direccion_servidor.sin_port = htons(PUERTO_SERVIDOR);
    direccion_servidor.sin_addr.s_addr = inet_addr(DIRECCION_SERVIDOR);

    /* Conectar al servidor */
    if (connect(socket_cliente, (struct sockaddr*)&direccion_servidor, sizeof(direccion_servidor)) != 0) {
        fprintf(stderr, COLOR_ROJO "[CLIENTE-error]: Error al conectar con el servidor. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        close(socket_cliente);
        return -1;
    }
    printf(COLOR_MAGENTA "[CLIENTE]: Conectado al servidor %s en el puerto %d.\n" COLOR_RESET, 
           DIRECCION_SERVIDOR, PUERTO_SERVIDOR);

    /* Asignar memoria para el descriptor de socket para pasar a los hilos */
    int* puntero_socket = malloc(sizeof(int));
    if (puntero_socket == NULL) {
        fprintf(stderr, COLOR_ROJO "[CLIENTE-error]: Error al asignar memoria.\n" COLOR_RESET);
        close(socket_cliente);
        return -1;
    }
    *puntero_socket = socket_cliente;
    
    /* Crear hilos para enviar y recibir */
    if (pthread_create(&id_hilo_recibir, NULL, hilo_recibir, puntero_socket) != 0) {
        fprintf(stderr, COLOR_ROJO "[CLIENTE-error]: Error al crear hilo de recepción. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        free(puntero_socket);
        close(socket_cliente);
        return -1;
    }
    
    if (pthread_create(&id_hilo_enviar, NULL, hilo_enviar, puntero_socket) != 0) {
        fprintf(stderr, COLOR_ROJO "[CLIENTE-error]: Error al crear hilo de envío. %d: %s\n" COLOR_RESET, 
                errno, strerror(errno));
        free(puntero_socket);
        close(socket_cliente);
        return -1;
    }
    
    /* Esperar a que los hilos terminen */
    pthread_join(id_hilo_enviar, NULL);
    pthread_cancel(id_hilo_recibir);  // Forzar terminación del hilo de recepción
    pthread_join(id_hilo_recibir, NULL);
    
    free(puntero_socket);
    close(socket_cliente);
    return 0;
}
