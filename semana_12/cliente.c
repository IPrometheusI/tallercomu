/*************************************
 * cliente_mariadb.c – Chat / TIFF / roles / WHO / DEST
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <ctype.h>

#define SERVER_IP   (getenv("SERVER_IP") ? getenv("SERVER_IP") : "localhost")
#define SERVER_PORT 8080
#define BUFFER_SIZE 4096

volatile sig_atomic_t running = 1;
char my_role      = '?';   /* A/B/C asignado por el servidor   */
char current_dest = 'A';   /* destino actual (/dest)           */

/* ---------- utilidades TIFF ---------- */
unsigned char *file2buf(const char *p,long *tam){
    FILE *fp=fopen(p,"rb"); if(!fp){perror("fopen");return NULL;}
    fseek(fp,0,SEEK_END); long sz=ftell(fp); rewind(fp);
    unsigned char *buf=malloc(sz); if(!buf){fclose(fp);return NULL;}
    if(fread(buf,1,sz,fp)!=(size_t)sz){free(buf);fclose(fp);return NULL;}
    fclose(fp); *tam=sz; return buf;
}
void buf2file_show(const char *o,const unsigned char *b,long t){
    FILE *fp=fopen(o,"wb"); if(!fp){perror("fopen");return;}
    fwrite(b,1,t,fp); fclose(fp);
    char cmd[256]; snprintf(cmd,sizeof cmd,"xdg-open %s",o); system(cmd);
}


/* Imprime una línea recibida, quitando '\n' final y luego muestra prompt */
static void mostrar_linea(const char *s)
{
    char tmp[BUFFER_SIZE + 1];
    strncpy(tmp, s, sizeof tmp);
    tmp[BUFFER_SIZE] = '\0';

    size_t l = strlen(tmp);
    if (l && tmp[l-1] == '\n') tmp[l-1] = '\0';

    printf("\n%s\nEnviar: ", tmp);
    fflush(stdout);
}

static void bye_and_quit(const char *msg)
{
    printf("\n< %s\n", msg);
    fflush(stdout);
    raise(SIGINT);                 /* emula Ctrl‑C */
}


/* ---------- hilo recepción ---------- */
void *thr_recv(void *arg)
{
    int fd = *(int *)arg;
    char buf[BUFFER_SIZE + 1];

    while (running) {
        int n = recv(fd, buf, BUFFER_SIZE, 0);
        if (n <= 0) {
            bye_and_quit("Servidor desconectado");
            break;
        }

        buf[n] = '\0';


        /* --- servidor ordena salir --- */
        if (!strncmp(buf, "EXIT", 4)) {
            bye_and_quit("El servidor solicitó desconexión");
            break;
        }
        /* --- servidor se apaga --- */
        if (!strncmp(buf, "SERVER_DOWN", 11)) {
            bye_and_quit("Servidor desconectado");
            break;
        }



        /* --- rol asignado --- */
        if (!strncmp(buf, "ROLE ", 5)) {
            my_role = toupper(buf[5]);
            printf("\n*** Eres el cliente %c ***\nEnviar: ", my_role);
            fflush(stdout);
            continue;
        }

        /* --- respuesta WHO --- */
        if (!strncmp(buf, "WHO ", 4)) {
            mostrar_linea(buf);
            continue;
        }

        /* --- recepción de TIFF --- */
        if (!strncmp(buf, "TIFF_INCOMING", 13)) {
            long sz; char name[128];
            char *nl = memchr(buf, '\n', n);
            int hdr_len = nl ? (nl - buf) + 1 : n;

            if (sscanf(buf, "TIFF_INCOMING %ld %127s", &sz, name) == 2) {
                unsigned char *ibuf = malloc(sz);
                if (!ibuf) goto fin;

                long rec = 0;
                if (n > hdr_len) {
                    int ya = n - hdr_len;
                    memcpy(ibuf, buf + hdr_len, ya);
                    rec = ya;
                }
                while (rec < sz) {
                    int r = recv(fd, ibuf + rec, sz - rec, 0);
                    if (r <= 0) { free(ibuf); goto fin; }
                    rec += r;
                }

                char out[256];
                snprintf(out, sizeof out, "rec_%s", name);
                buf2file_show(out, ibuf, sz);
                free(ibuf);
            }
            printf("\nEnviar: "); fflush(stdout);   /* ← salto extra */
            continue;
        }

        /* --- texto normal --- */
        mostrar_linea(buf);   /* usa la helper */
    }
fin:
    return NULL;
}



/* ---------- hilo envío ---------- */
void *thr_send(void *arg){
    int fd=*(int*)arg;                /* mismo malloc           */
    char line[BUFFER_SIZE];

    while (running) {
        printf("Enviar: "); fflush(stdout);
        if (!fgets(line, sizeof line, stdin)) break;

        /* --- quita el '\n' final --- */
        line[strcspn(line, "\n")] = '\0';

        /* ---------- /exit ---------- */
        if (strcmp(line, "/exit") == 0) {
            send(fd, "EXIT\n", 5, 0);          /* avisa al servidor */
            printf("Saliendo…\n"); fflush(stdout);
            raise(SIGINT);                      /* simula Ctrl‑C */
            break;                              /* por si el raise falla */
        }

        /* ---------- /who ---------- */
        if (strcmp(line, "/who") == 0) {
            send(fd, "WHO\n", 4, 0);
            continue;
        }

        /* ---------- /dest X ---------- */
        if (!strncmp(line, "/dest ", 6)) {
            char d = toupper(line[6]);
            if (d == 'A' || d == 'B' || d == 'C') {
                current_dest = d;
                printf("Destino cambiado a %c\n", current_dest);
            } else {
                puts("Destino inválido (A, B o C)");
            }
            continue;
        }

        /* ---------- send_tiff X file ---------- */
        if (!strncmp(line, "send_tiff", 9)) {
            char dst, archivo[128];
            if (sscanf(line, "send_tiff %c %127s", &dst, archivo) == 2) {
                long sz; unsigned char *ibuf = file2buf(archivo, &sz);
                if (!ibuf) { puts("No se pudo abrir el archivo"); continue; }

                char head[256];
                snprintf(head, sizeof head,
                         "TIFF_INCOMING %c %ld %s\n", dst, sz, archivo);
                send(fd, head, strlen(head), 0);

                long sent = 0;
                while (sent < sz) {
                    int s = send(fd, ibuf + sent, sz - sent, 0);
                    if (s <= 0) break;
                    sent += s;
                }
                free(ibuf);
                continue;
            }
            puts("Uso: send_tiff <dest> <archivo>");
            continue;
        }

        /* ---------- texto normal ---------- */
        char tx[BUFFER_SIZE + 3];
        snprintf(tx, sizeof tx, "%c_%s", current_dest, line);
        send(fd, tx, strlen(tx), 0);
    }

    return NULL;
}

/* ---------- main ---------- */
int main(void){
    signal(SIGPIPE,SIG_IGN);

    int s = socket(AF_INET,SOCK_STREAM,0);
    if(s<0){perror("socket");return 1;}

    struct sockaddr_in sa={0};
    sa.sin_family=AF_INET; sa.sin_port=htons(SERVER_PORT);
    if(inet_pton(AF_INET,SERVER_IP,&sa.sin_addr)<=0){
        perror("inet_pton"); close(s); return 1;
    }
    if(connect(s,(void*)&sa,sizeof sa)<0){perror("connect"); close(s); return 1;}

    puts("Conectado.\n");

    int *p = malloc(sizeof(int));
    if(!p){perror("malloc");close(s);return 1;}
    *p = s;

    pthread_t hRx,hTx;
    pthread_create(&hRx,NULL,thr_recv,p);
    pthread_create(&hTx,NULL,thr_send,p);

    pthread_join(hRx,NULL);
    pthread_join(hTx,NULL);

    free(p);
    close(s);
    return 0;
}
