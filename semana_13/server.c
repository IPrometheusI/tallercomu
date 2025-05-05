/*************************************
 * server_mariadb.c – Chat + TIFF + Login + Saldo
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <signal.h>
#include <ctype.h>
#include <mariadb/mysql.h>

#include "db.h"                /* ──► db_connect, db_login… */

#define PORT           8080
#define BUFFER_SIZE    4096
#define MAX_CLIENTES   10
#define NUM_CLIENTES   3              /* A, B, C */

volatile sig_atomic_t running = 1;
static volatile char  srv_dest = '*'; /* ‘*’ = broadcast */

/* ----------------------------------  */
/* Estado de cada cliente conectado    */
typedef struct {
    int   sock;
    char  nombre[64];
    long long   saldo;
    char  rol;     /* A/B/C */
    int   logged;  /* 0 = espera login, 1 = chat */
} ClientInfo;

ClientInfo cli[NUM_CLIENTES];         /* índice 0‑2 = A/B/C */

pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;

/* ---------- conexión global a MariaDB ---------- */
static MYSQL *db = NULL;

/* ---------- utilidades TIFF ---------- */
unsigned char *file2buf(const char *p,long *tam){
    FILE *fp=fopen(p,"rb"); if(!fp){perror("fopen");return NULL;}
    fseek(fp,0,SEEK_END); long sz=ftell(fp); rewind(fp);
    unsigned char *buf=malloc(sz); if(!buf){fclose(fp);return NULL;}
    if(fread(buf,1,sz,fp)!=(size_t)sz){free(buf);fclose(fp);return NULL;}
    fclose(fp); *tam=sz; return buf;
}
/* ------------------------------------- */

static void banner(void){
    puts("\nEstado:");
    for(int i=0;i<NUM_CLIENTES;i++){
        if(cli[i].sock)
            printf(" %c: %s (saldo %lld)\n",'A'+i,cli[i].nombre,cli[i].saldo);
        else
            printf(" %c: libre\n",'A'+i);
    }
}

/* ---------- signal SIGINT ---------- */
static void sigint_srv(int sig){
    (void)sig;
    const char down[] = "SERVER_DOWN\n";
    for(int i=0;i<NUM_CLIENTES;i++)
        if(cli[i].sock) write(cli[i].sock,down,sizeof down-1);
    write(STDERR_FILENO,"\n[SERVER] Apagando…\n",20);
    _exit(0);
}

/* ---------- enviar helper ---------- */
static void safe_send(int fd,const char *msg){
    send(fd,msg,strlen(msg),0);
}

/* ---------- hilo cliente ---------- */
static void *thr_client(void *arg){
    int idx = *(int*)arg; free(arg);
    ClientInfo *c = &cli[idx];
    int fd = c->sock;
    char buf[BUFFER_SIZE+1];

    /* 1. Enviar menú login/registro */
    safe_send(fd,"LOGIN_MENU\n");

    while(running){
        int n=recv(fd,buf,BUFFER_SIZE,0);
        if(n<=0) break;
        buf[n]='\0';

        /* ------------------- fase Auth ------------------- */
        if(!c->logged){
            if(!strncmp(buf,"LOGIN_REQ",9)){
                char user[64],pass[64];
                if(sscanf(buf,"LOGIN_REQ %63s %63s",user,pass)==2){
                    long long saldo;
                    int rc=db_login(db,user,pass,&saldo);
                    if(rc==0){          /* OK */
                        strncpy(c->nombre,user,sizeof c->nombre);
                        c->saldo = saldo;
                        c->logged=1;
                        char ok[64]; snprintf(ok,sizeof ok,"LOGIN_OK %lld\n",saldo);
                        safe_send(fd,ok);
                    }else{
                        safe_send(fd,"LOGIN_ERR\n");
                    }
                }
                continue;
            }
            if(!strncmp(buf,"REG_REQ",7)){
                char user[64],pass[64];
                if(sscanf(buf,"REG_REQ %63s %63s",user,pass)==2){
                    int rc=db_register(db,user,pass,10); /* saldo inicial 10 */
                    if(rc==0){
                        strncpy(c->nombre,user,sizeof c->nombre);
                        c->saldo = 10; c->logged=1;
                        safe_send(fd,"REG_OK 10\n");
                    }else safe_send(fd,"REG_ERR\n");
                }
                continue;
            }
            /* Mientras no se logee, ignora todo */
            continue;
        }

        /* ------------------- comandos de saldo ------------------- */
        if(!strncmp(buf,"SALDO_REQ",9)){
            char msg[64]; snprintf(msg,sizeof msg,"SALDO_RESP %lld\n",c->saldo);
            safe_send(fd,msg); continue;
        }
        if(!strncmp(buf,"BUY_REQ",7)){
            long long cant=atoll(buf+8);
            if(cant==5||cant==10||cant==25||cant==50||cant==100){
                c->saldo += cant;
                db_update_saldo(db,c->nombre,c->saldo);
                char ok[64]; snprintf(ok,sizeof ok,"BUY_OK %lld\n",c->saldo);
                safe_send(fd,ok);
            }else safe_send(fd,"BUY_MENU\n");
            continue;
        }

        /* ------------------- WHO ------------------- */
        if(!strncasecmp(buf,"WHO",3)){
            char reply[64];
            pthread_mutex_lock(&mx);
            snprintf(reply,sizeof reply,"WHO  A:%s  B:%s  C:%s\n",
                     cli[0].sock?"conectado":"libre",
                     cli[1].sock?"conectado":"libre",
                     cli[2].sock?"conectado":"libre");
            pthread_mutex_unlock(&mx);
            safe_send(fd,reply); continue;
        }

        /* ------------------- Texto / TIFF ------------------- */
        int costo = 0;
        int is_tiff = !strncmp(buf,"TIFF_INCOMING",13);
        if(is_tiff) costo = 5; else costo = 1;

        if(c->saldo < costo){
            safe_send(fd,"NO_SALDO\n"); continue;
        }

        /* texto con prefijo X_ */
        if(!is_tiff && buf[1]=='_' && toupper(buf[0])>='A' && toupper(buf[0])<='C'){
            int didx = toupper(buf[0])- 'A';
            pthread_mutex_lock(&mx);
            int dfd = cli[didx].sock;
            pthread_mutex_unlock(&mx);
            if(dfd) send(dfd,buf+2,n-2,0);
            c->saldo -= costo;
            db_update_saldo(db,c->nombre,c->saldo);
            continue;
        }

        /* TIFF o broadcast */
        if(is_tiff){
            /* cobrar al emisor después de reenviar como antes */
            /* ... código TIFF existente sin cambio ...  (omitido por espacio) */
            c->saldo -= costo;
            db_update_saldo(db,c->nombre,c->saldo);
            continue;
        }

        /* broadcast (sin prefijo) */
        pthread_mutex_lock(&mx);
        for(int i=0;i<NUM_CLIENTES;i++)
            if(cli[i].sock && cli[i].sock!=fd) send(cli[i].sock,buf,n,0);
        pthread_mutex_unlock(&mx);
        c->saldo -= costo;
        db_update_saldo(db,c->nombre,c->saldo);
    }

    close(fd);
    pthread_mutex_lock(&mx);
    cli[idx].sock = 0; cli[idx].logged=0; cli[idx].nombre[0]='\0';
    pthread_mutex_unlock(&mx);
    banner();
    return NULL;
}

/* ---------- hilo consola ---------- */
void *thr_console(void *arg){
    char line[BUFFER_SIZE];
    (void)arg;
    while(fgets(line,sizeof line,stdin)){
        line[strcspn(line,"\n")] = '\0';
        /* destinos A/B/C/TODOS igual que antes… */
        /* /exit envía EXIT\n igual que antes…   */
        /* texto normal usa srv_dest, igual.     */
        /* (código de consola anterior se puede reutilizar)*/
    }
    return NULL;
}

/* ---------- main ---------- */
int main(void){
    signal(SIGPIPE,SIG_IGN);
    signal(SIGINT, sigint_srv);

    /* conectar a MariaDB */
    db = db_connect("18.191.166.96","riveracom","covid","chatdb",3306);
    if(!db){ fprintf(stderr,"No se pudo conectar a DB\n"); return 1; }

    int srv = socket(AF_INET,SOCK_STREAM,0);
    int opt=1; setsockopt(srv,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof opt);
    struct sockaddr_in sa={0}; sa.sin_family=AF_INET; sa.sin_port=htons(PORT);
    sa.sin_addr.s_addr=INADDR_ANY;
    bind(srv,(void*)&sa,sizeof sa); listen(srv,MAX_CLIENTES);
    puts("Servidor listo."); banner();

    pthread_t hc; pthread_create(&hc,NULL,thr_console,NULL);

    while(running){
        struct sockaddr_in ca; socklen_t l=sizeof ca;
        int cfd=accept(srv,(void*)&ca,&l); if(cfd<0) continue;

        int idx=-1;
        pthread_mutex_lock(&mx);
        for(int i=0;i<NUM_CLIENTES;i++)
            if(!cli[i].sock){ idx=i; break; }
        if(idx!=-1){
            cli[idx].sock=cfd; cli[idx].rol='A'+idx; cli[idx].logged=0;
        }
        pthread_mutex_unlock(&mx);

        if(idx==-1){           /* lleno */
            safe_send(cfd,"SERVER_FULL\n"); close(cfd); continue;
        }

        printf("Cliente conectado desde %s:%d (rol %c)\n",
               inet_ntoa(ca.sin_addr),ntohs(ca.sin_port),'A'+idx);

        int *pp=malloc(sizeof(int)); *pp=idx;
        pthread_t h; pthread_create(&h,NULL,thr_client,pp);
        pthread_detach(h);
    }
    close(srv); db_close(db);
    return 0;
}
