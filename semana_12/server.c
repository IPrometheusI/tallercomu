/*************************************
 * server_mariadb.c – Chat + TIFF + roles + WHO
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <signal.h>
#include <ctype.h>

#define PORT           8080
#define BUFFER_SIZE    4096
#define MAX_CLIENTES   10
#define NUM_CLIENTES   3          /* A, B, C */

volatile sig_atomic_t running = 1;
static volatile char srv_dest = '*';   /* ‘*’ = broadcast */


/* sockets A/B/C y tablas de ocupación & destino */
int cli_fd [NUM_CLIENTES] = {0};
int ocupado[NUM_CLIENTES] = {0};
int destino[NUM_CLIENTES] = {0};

pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;

/* ---------- utilidades TIFF ---------- */
__attribute__((unused))
static void imprimirHex(const unsigned char *b,long sz,int max){
    for(long i=0;i<sz&&i<max;i++) printf("%02X ",b[i]);
    if(sz>max) printf("... (%ld bytes más)",sz-max);
    puts("");
}
unsigned char *file2buf(const char *p,long *tam){
    FILE *fp=fopen(p,"rb"); if(!fp){perror("fopen");return NULL;}
    fseek(fp,0,SEEK_END); long sz=ftell(fp); rewind(fp);
    unsigned char *buf=malloc(sz); if(!buf){fclose(fp);return NULL;}
    if(fread(buf,1,sz,fp)!=(size_t)sz){free(buf);fclose(fp);return NULL;}
    fclose(fp); *tam=sz; return buf;
}
void buf2file_show(const char *out,const unsigned char *buf,long tam){
    FILE *fp=fopen(out,"wb"); if(!fp){perror("fopen");return;}
    fwrite(buf,1,tam,fp); fclose(fp);
    char cmd[256]; snprintf(cmd,sizeof cmd,"xdg-open %s",out); system(cmd);
}
/* ------------------------------------- */

static void banner(void){
    puts("\nEstado:");
    for(int i=0;i<NUM_CLIENTES;i++)
        printf(" %c: %s\n",'A'+i, ocupado[i]?"conectado":"libre");
}


static void sigint_srv(int sig)
{
    (void)sig;
    static const char down[] = "SERVER_DOWN\n";
    for (int i = 0; i < NUM_CLIENTES; i++)
        if (cli_fd[i])                        /* write() es seguro       */
            write(cli_fd[i], down, sizeof(down) - 1);

    /* Mensaje local en stderr */
    static const char bye[] = "\n[SERVER] Apagando por Ctrl‑C…\n";
    write(STDERR_FILENO, bye, sizeof(bye) - 1);

    _exit(0); 
}


/* ---------- hilo de recepción por cliente ---------- */
void *thr_recv(void *arg)
{
    int sock = *(int *)arg;          /* malloc en main()          */
    char buf[BUFFER_SIZE + 1];       /* +1 para terminador '\0'    */

    while (running) {
        int n = recv(sock, buf, BUFFER_SIZE, 0);
        if (n <= 0) break;
        buf[n] = '\0';

        /* --- comando WHO --- */
        if (!strncasecmp(buf, "WHO", 3)) {
            char reply[64];
            pthread_mutex_lock(&mx);
            snprintf(reply, sizeof reply,
                     "WHO  A:%s  B:%s  C:%s\n",
                     ocupado[0] ? "conectado" : "libre",
                     ocupado[1] ? "conectado" : "libre",
                     ocupado[2] ? "conectado" : "libre");
            pthread_mutex_unlock(&mx);
            send(sock, reply, strlen(reply), 0);
            continue;
        }

        /* --- cabecera TIFF --- */
        if (!strncmp(buf, "TIFF_INCOMING", 13)) {
            char d; long sz; char fname[128];

            /* Busca fin de línea para separar cabecera de binario   */
            char *nl      = memchr(buf, '\n', n);
            int   hdr_len = nl ? (nl - buf) + 1 : n;   /* incluye '\n' */

            if (sscanf(buf, "TIFF_INCOMING %c %ld %127s", &d, &sz, fname) == 3) {
                unsigned char *ibuf = malloc(sz);
                if (!ibuf) goto fin;

                long rec = 0;

                /* ¿Ya llegaron bytes de la imagen en este mismo recv()? */
                if (n > hdr_len) {
                    int ya = n - hdr_len;
                    memcpy(ibuf, buf + hdr_len, ya);
                    rec = ya;
                }

                /* Completa recepción del TIFF                           */
                while (rec < sz) {
                    int r = recv(sock, ibuf + rec, sz - rec, 0);
                    if (r <= 0) { free(ibuf); goto fin; }
                    rec += r;
                }

                /* Reenvía al destino (A/B/C)                            */
                int idx = toupper(d) - 'A';
                int dfd = 0;
                pthread_mutex_lock(&mx);
                if (idx >= 0 && idx < NUM_CLIENTES) dfd = cli_fd[idx];
                pthread_mutex_unlock(&mx);

                if (dfd) {
                    char head[256];
                    snprintf(head, sizeof head, "TIFF_INCOMING %ld %s\n", sz, fname);
                    send(dfd, head, strlen(head), 0);

                    long sent = 0;
                    while (sent < sz) {
                        int s = send(dfd, ibuf + sent, sz - sent, 0);
                        if (s <= 0) break;
                        sent += s;
                    }
                }
                free(ibuf);
            }
            continue;
        }

        /* --- aviso de salida de un cliente --- */
        if (!strncmp(buf, "EXIT", 4)) {
            char who = '?';
            pthread_mutex_lock(&mx);
            for (int i = 0; i < NUM_CLIENTES; i++)
                if (cli_fd[i] == sock) { who = 'A' + i; break; }
            pthread_mutex_unlock(&mx);
            if (who != '?')
                printf(">> Cliente %c se desconectó\n", who);
            goto fin;        /* cierra socket y limpia tablas */
        }

        /* --- texto con prefijo X_  (A_, B_, C_) --- */
        if (n >= 2 && buf[1] == '_' &&
            toupper(buf[0]) >= 'A' && toupper(buf[0]) <= 'C') {

            int idx;
            int dest_fd;

            idx = toupper(buf[0]) - 'A';

            pthread_mutex_lock(&mx);
            dest_fd = cli_fd[idx];
            pthread_mutex_unlock(&mx);

            if (dest_fd && dest_fd != sock)
                send(dest_fd, buf + 2, n - 2, 0);   /* salta “X_” */

            continue;                               /* no rebroadcast */
        }

        /* --- broadcast sin prefijo --- */
        pthread_mutex_lock(&mx);
        for (int i = 0; i < NUM_CLIENTES; i++)
            if (cli_fd[i] && cli_fd[i] != sock)
                send(cli_fd[i], buf, n, 0);
        pthread_mutex_unlock(&mx);

    }

fin:
    pthread_mutex_lock(&mx);
    for (int i = 0; i < NUM_CLIENTES; i++) {
        if (cli_fd[i] == sock) { cli_fd[i] = 0; ocupado[i] = 0; }
        if (destino[i] == sock) destino[i] = 0;
    }
    pthread_mutex_unlock(&mx);
    close(sock);
    return NULL;
}



/* ---------- hilo consola del servidor ---------- */
void *thr_console(void *arg)
{
    (void)arg;
    char line[BUFFER_SIZE];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\n")] = '\0';      /* quita '\n' */

        /* --- comandos destino --- */
        if (!strcmp(line, "/A") || !strcmp(line, "/B") || !strcmp(line, "/C")) {
            srv_dest = toupper(line[1]);
            printf("[SERVER] Destino → %c\n", srv_dest);
            continue;
        }
        if (!strcmp(line, "/ALL") || !strcmp(line, "/*")) {
            srv_dest = '*';  puts("[SERVER] Destino → TODOS");
            continue;
        }

        /* --- /exit ---  (mata al destino actual o a todos) */
        if (!strcmp(line, "/exit")) {
            pthread_mutex_lock(&mx);
            if (srv_dest == '*') {
                for (int i = 0; i < NUM_CLIENTES; i++)
                    if (cli_fd[i]) send(cli_fd[i], "EXIT\n", 5, 0);
            } else {
                int idx = srv_dest - 'A';
                if (idx >= 0 && idx < NUM_CLIENTES && cli_fd[idx])
                    send(cli_fd[idx], "EXIT\n", 5, 0);
            }
            pthread_mutex_unlock(&mx);
            continue;
        }

        /* --- texto normal desde el servidor --- */
        pthread_mutex_lock(&mx);
        if (srv_dest == '*') {                                  /* broadcast */
            for (int i = 0; i < NUM_CLIENTES; i++)
                if (cli_fd[i]) send(cli_fd[i], line, strlen(line), 0);
        } else {                                                /* a uno solo */
            int idx = srv_dest - 'A';
            if (idx >= 0 && idx < NUM_CLIENTES && cli_fd[idx]) {
                char msg[BUFFER_SIZE + 3];
                snprintf(msg, sizeof msg, "%c_%s", srv_dest, line);
                send(cli_fd[idx], msg, strlen(msg), 0);
            }
        }
        pthread_mutex_unlock(&mx);
    }
    return NULL;
}

/* ---------- main ---------- */
int main(void){
    signal(SIGPIPE,SIG_IGN);
    signal(SIGINT, sigint_srv);


    int srv = socket(AF_INET,SOCK_STREAM,0);
    int opt = 1; setsockopt(srv,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof opt);

    struct sockaddr_in sa = {0};
    sa.sin_family      = AF_INET;
    sa.sin_port        = htons(PORT);
    sa.sin_addr.s_addr = INADDR_ANY;
    bind(srv,(void*)&sa,sizeof sa);
    listen(srv,MAX_CLIENTES);
    puts("Servidor listo.");

    pthread_t hcon; pthread_create(&hcon,NULL,thr_console,NULL);

    while(running){
        struct sockaddr_in ca; socklen_t l=sizeof ca;
        int cfd = accept(srv,(void*)&ca,&l);
        if(cfd<0) continue;

        printf("\nCliente %s:%d conectado\n",
               inet_ntoa(ca.sin_addr), ntohs(ca.sin_port));

        /* asignar rol A/B/C */
        int idx = -1;
        pthread_mutex_lock(&mx);
        for(int i=0;i<NUM_CLIENTES;i++)
            if(!ocupado[i]){ cli_fd[i]=cfd; ocupado[i]=cfd; idx=i; break;}
        pthread_mutex_unlock(&mx);

        if(idx!=-1){
            char msg[16];
            snprintf(msg,sizeof msg,"ROLE %c\n",'A'+idx);
            send(cfd,msg,strlen(msg),0);
        }
        banner();

        int *p = malloc(sizeof(int)); *p = cfd;
        pthread_t h; pthread_create(&h,NULL,thr_recv,p);
        pthread_detach(h);
    }
    close(srv);
    return 0;
}
