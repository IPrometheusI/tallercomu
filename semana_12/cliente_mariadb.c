/*************************************
 * cliente_mariadb.c – Chat / envío TIFF
 *************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>

#define SERVER_IP   "3.16.47.34"
#define SERVER_PORT 8080
#define BUFFER_SIZE 4096

volatile sig_atomic_t running = 1;

/* --------- utilidades TIFF ---------- */
unsigned char *file2buf(const char *ruta,long *tam){
    FILE *fp=fopen(ruta,"rb"); if(!fp){perror("fopen");return NULL;}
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

/* ------------ hilo Rx --------------- */
void *thr_recv(void *arg){
    int fd=*(int*)arg; free(arg);
    char buf[BUFFER_SIZE];

    while(running){
        int n=recv(fd,buf,sizeof buf,0);
        if(n<=0) break;
        buf[n]='\0';

        if(!strncmp(buf,"TIFF_INCOMING",13)){
            long sz; char name[128];
            if(sscanf(buf,"TIFF_INCOMING %ld %127s",&sz,name)==2){
                unsigned char *ibuf=malloc(sz);
                long rec=0;
                while(rec<sz){
                    int r=recv(fd,ibuf+rec,sz-rec,0);
                    if(r<=0){free(ibuf);goto fin;} rec+=r;
                }
                char out[256]; snprintf(out,sizeof out,"rec_%s",name);
                buf2file_show(out,ibuf,sz); free(ibuf);
            }
            printf("Enviar: "); fflush(stdout);
            continue;
        }

        printf("\n< %sEnviar: ",buf); fflush(stdout);
        if(!strncmp(buf,"exit",4)) running=0;
    }
fin:
    return NULL;
}

/* ------------ hilo Tx --------------- */
void *thr_send(void *arg){
    int fd=*(int*)arg;              /* mismo malloc – no se libera aquí */
    char line[BUFFER_SIZE];

    while(running){
        printf("Enviar: "); fflush(stdout);
        if(!fgets(line,sizeof line,stdin)) break;

        if(!strncmp(line,"send_tiff",9)){
            line[strcspn(line,"\n")]='\0';
            char dst,archivo[128];
            if(sscanf(line,"send_tiff %c %127s",&dst,archivo)==2){
                long sz; unsigned char *ibuf=file2buf(archivo,&sz);
                if(!ibuf){puts("No se pudo abrir archivo");continue;}
                char head[256];
                snprintf(head,sizeof head,
                         "TIFF_INCOMING %c %ld %s\n",dst,sz,archivo);
                send(fd,head,strlen(head),0);
                long sent=0;
                while(sent<sz){
                    int s=send(fd,ibuf+sent,sz-sent,0);
                    if(s<=0){
                        break;
                    }
                    sent+=s;
                }
                free(ibuf); continue;
            }else{ puts("Uso: send_tiff <dest> <archivo>"); continue; }
        }

        send(fd,line,strlen(line),0);
        if(!strncmp(line,"exit",4)) running=0;
    }
    return NULL;
}

/* --------------- main ---------------- */
int main(void){
    signal(SIGPIPE,SIG_IGN);

    int s=socket(AF_INET,SOCK_STREAM,0);
    struct sockaddr_in sa={0};
    sa.sin_family=AF_INET; sa.sin_port=htons(SERVER_PORT);
    inet_pton(AF_INET,SERVER_IP,&sa.sin_addr);
    if(connect(s,(void*)&sa,sizeof sa)<0){perror("connect");return 1;}

    puts("Conectado.\n");

    int *p=malloc(sizeof(int)); *p=s;
    pthread_t hRx,hTx;
    pthread_create(&hRx,NULL,thr_recv,p);
    pthread_create(&hTx,NULL,thr_send,p);

    pthread_join(hRx,NULL);
    pthread_join(hTx,NULL);
    close(s);
    return 0;
}
