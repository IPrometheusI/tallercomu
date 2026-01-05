/*************************************
 * server_mariadb.c – Chat + TIFF + Login + Saldo
 *************************************/

#include "libs/db.h" /* ──► db_connect, db_login… */
#include <arpa/inet.h>
#include <ctype.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PORT 8080
#define BUFFER_SIZE 4096
#define MAX_CLIENTES 10
#define NUM_CLIENTES 3 /* A, B, C */

volatile sig_atomic_t running = 1;
static volatile char srv_dest = '*'; /* ‘*’ = broadcast */

/* ----------------------------------  */
/* Estado de cada cliente conectado    */
typedef struct {
  int sock;
  char nombre[64];
  long long saldo;
  char rol;    /* A/B/C */
  int logged;  /* 0 = espera login, 1 = chat */
  int blocked; /* 0 = puede enviar, 1 = sin saldo */
} ClientInfo;

ClientInfo cli[NUM_CLIENTES]; /* índice 0‑2 = A/B/C */

pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;

/* ---------- conexión global a MariaDB ---------- */
static MYSQL *db = NULL;

/* ---------- utilidades TIFF ---------- */
/*----------------------------
 * Function: file2buf
 * ----------------------------
 * Lee un archivo binario completo y lo retorna en memoria.
 *
 * Arguments:
 *	p: Ruta del archivo a leer.
 *	tam: Salida con el tamaño leído.
 *
 * Return:
 *	Puntero al buffer o NULL si ocurre un error.
 */
unsigned char *file2buf(const char *p, long *tam) {
  FILE *fp = fopen(p, "rb");
  if (!fp) {
    perror("fopen");
    return NULL;
  }
  fseek(fp, 0, SEEK_END);
  long sz = ftell(fp);
  rewind(fp);
  unsigned char *buf = malloc(sz);
  if (!buf) {
    fclose(fp);
    return NULL;
  }
  if (fread(buf, 1, sz, fp) != (size_t)sz) {
    free(buf);
    fclose(fp);
    return NULL;
  }
  fclose(fp);
  *tam = sz;
  return buf;
}
/* ------------------------------------- */

/*----------------------------
 * Function: banner
 * ----------------------------
 * Imprime el estado actual de los clientes conectados.
 *
 * Arguments:
 *	Ninguno.
 *
 * Return:
 *	No retorna valor.
 */
static void banner(void) {
  puts("\nEstado:");
  for (int i = 0; i < NUM_CLIENTES; i++) {
    if (cli[i].sock)
      printf(" %c: %s (saldo %lld)\n", 'A' + i, cli[i].nombre, cli[i].saldo);
    else
      printf(" %c: libre\n", 'A' + i);
  }
}

/* ---------- signal SIGINT ---------- */
/*----------------------------
 * Function: sigint_srv
 * ----------------------------
 * Maneja SIGINT, notifica a clientes y termina el servidor.
 *
 * Arguments:
 *	sig: Señal recibida.
 *
 * Return:
 *	No retorna valor.
 */
static void sigint_srv(int sig) {
  (void)sig;
  const char down[] = "SERVER_DOWN\n";
  for (int i = 0; i < NUM_CLIENTES; i++)
    if (cli[i].sock)
      write(cli[i].sock, down, sizeof down - 1);
  const char bye[] = "\n[SERVER] Apagando…\n";
  write(STDERR_FILENO, bye, sizeof bye - 1);
  fflush(stdout);
  _exit(0);
}

/* ---------- enviar helper ---------- */
/*----------------------------
 * Function: safe_send
 * ----------------------------
 * Envía un mensaje de texto al socket indicado.
 *
 * Arguments:
 *	fd: Descriptor del socket destino.
 *	msg: Mensaje a enviar.
 *
 * Return:
 *	No retorna valor.
 */
static void safe_send(int fd, const char *msg) {
  send(fd, msg, strlen(msg), 0);
}

/* ---------- hilo cliente ---------- */
/*----------------------------
 * Function: thr_client
 * ----------------------------
 * Atiende el flujo de un cliente (login, chat, TIFF y saldo).
 *
 * Arguments:
 *	arg: Índice del cliente en la tabla global.
 *
 * Return:
 *	Puntero NULL al finalizar el hilo.
 */
static void *thr_client(void *arg) {
  int idx = *(int *)arg;
  free(arg);
  ClientInfo *c = &cli[idx];
  int fd = c->sock;
  char buf[BUFFER_SIZE + 1];

  /* 1. Enviar menú login/registro */
  safe_send(fd, "LOGIN_MENU\n");

  while (running) {
    int n = recv(fd, buf, BUFFER_SIZE, 0);
    if (n <= 0)
      break;
    buf[n] = '\0';

    /* --- cliente pide salir --- */
    if (!strncmp(buf, "EXIT", 4)) {
      safe_send(fd, "EXIT\n"); /* eco opcional */
      break;                   /* salimos y cerramos sock */
    }

    /* ------------------- fase Auth ------------------- */
    if (!c->logged) {
      if (!strncmp(buf, "LOGIN_REQ", 9)) {
        char user[64], pass[64];
        if (sscanf(buf, "LOGIN_REQ %63s %63s", user, pass) == 2) {
          long long saldo;
          int rc = db_login(db, user, pass, &saldo);
          if (rc == 0) { /* OK */
            strncpy(c->nombre, user, sizeof c->nombre);
            c->saldo = saldo;
            c->logged = 1;
            char ok[64];
            snprintf(ok, sizeof ok, "LOGIN_OK %lld\n", saldo);
            safe_send(fd, ok);
          } else {
            safe_send(fd, "LOGIN_ERR\n");
          }
        }
        continue;
      }
      if (!strncmp(buf, "REG_REQ", 7)) {
        char user[64], pass[64];
        if (sscanf(buf, "REG_REQ %63s %63s", user, pass) == 2) {
          int rc = db_register(db, user, pass, 10); /* saldo inicial 10 */
          if (rc == 0) {
            strncpy(c->nombre, user, sizeof c->nombre);
            c->saldo = 10;
            c->logged = 1;
            safe_send(fd, "REG_OK 10\n");
          } else
            safe_send(fd, "REG_ERR\n");
        }
        continue;
      }
      /* Mientras no se logee, ignora todo */
      continue;
    }

    /* ------------------- comandos de saldo ------------------- */
    if (!strncmp(buf, "SALDO_REQ", 9)) {
      char msg[64];
      snprintf(msg, sizeof msg, "SALDO_RESP %lld\n", c->saldo);
      safe_send(fd, msg);
      continue;
    }

    if (!strncmp(buf, "BUY_REQ", 7)) {
      long long cant = atoll(buf + 8);
      if (cant > 0) {
        c->saldo += cant;
        if (c->saldo > 0)
          c->blocked = 0;
        db_update_saldo(db, c->nombre, c->saldo);
        char ok[64];
        snprintf(ok, sizeof ok, "BUY_OK %lld\n", c->saldo);
        safe_send(fd, ok);
      } else
        safe_send(fd, "BUY_MENU\n");
      continue;
    }

    /* ------------------- WHO ------------------- */
    if (!strncasecmp(buf, "WHO", 3)) {
      char reply[64];
      pthread_mutex_lock(&mx);
      snprintf(reply, sizeof reply, "WHO  A:%s  B:%s  C:%s\n",
               cli[0].sock ? "conectado" : "libre",
               cli[1].sock ? "conectado" : "libre",
               cli[2].sock ? "conectado" : "libre");
      pthread_mutex_unlock(&mx);
      safe_send(fd, reply);
      continue;
    }

    /* ------------------- Texto / TIFF ------------------- */

    if (c->blocked) {
      safe_send(fd, "NO_SALDO\n");
      continue; /* ignora todo salvo /buy, /saldo, /who */
    }

    /* texto con prefijo X_ */

    int is_tiff = !strncmp(buf, "TIFF_INCOMING", 13);

    if (!is_tiff && buf[1] == '_' && toupper(buf[0]) >= 'A' &&
        toupper(buf[0]) <= 'C') {
      int didx = toupper(buf[0]) - 'A';
      int dfd;
      pthread_mutex_lock(&mx);
      dfd = cli[didx].sock;
      pthread_mutex_unlock(&mx);

      int bytes = n - 2; /* quitamos X_ */
      if (dfd) {
        int sent = send(dfd, buf + 2, bytes, 0);
        if (sent == bytes) {
          c->saldo -= bytes;
          if (c->saldo <= 0) {
            c->blocked = 1;
            safe_send(fd, "NO_SALDO\n");
          }
          db_update_saldo(db, c->nombre, c->saldo);
        }
      }
      continue;
    }

    /* ------------------- TIFF ------------------- */
    if (!strncmp(buf, "TIFF_INCOMING", 13)) {
      char d;
      long sz;
      char fname[128];
      char *nl = memchr(buf, '\n', n);
      int hdr_len = nl ? (nl - buf) + 1 : n;

      if (sscanf(buf, "TIFF_INCOMING %c %ld %127s", &d, &sz, fname) == 3) {
        unsigned char *ibuf = malloc(sz);
        if (!ibuf)
          continue;

        long rec = 0;
        if (n > hdr_len) {
          int ya = n - hdr_len;
          memcpy(ibuf, buf + hdr_len, ya);
          rec = ya;
        }
        while (rec < sz) {
          int r = recv(fd, ibuf + rec, sz - rec, 0);
          if (r <= 0) {
            free(ibuf);
            goto cerrar;
          }
          rec += r;
        }

        int didx = toupper(d) - 'A', dfd = 0;
        pthread_mutex_lock(&mx);
        if (didx >= 0 && didx < NUM_CLIENTES)
          dfd = cli[didx].sock;
        pthread_mutex_unlock(&mx);

        if (dfd) {
          char head[256];
          snprintf(head, sizeof head, "TIFF_INCOMING %ld %s\n", sz, fname);
          safe_send(dfd, head);

          usleep(200000);
          long sent = 0;
          while (sent < sz) {
            int s = send(dfd, ibuf + sent, sz - sent, 0);
            if (s <= 0)
              break;
            sent += s;
          }
          if (sent == sz) {
            c->saldo -= sz;
            if (c->saldo <= 0) {
              c->blocked = 1;
              safe_send(fd, "NO_SALDO\n");
            }
            db_update_saldo(db, c->nombre, c->saldo);
          }
        }
        free(ibuf);
      }
      continue;
    }

    /* -------- broadcast sin prefijo -------- */
    int ok = 0;
    pthread_mutex_lock(&mx);
    for (int i = 0; i < NUM_CLIENTES; i++)
      if (cli[i].sock && cli[i].sock != fd) {
        int s = send(cli[i].sock, buf, n, 0);
        if (s == n)
          ok = 1;
      }
    pthread_mutex_unlock(&mx);

    if (ok) {
      c->saldo -= n;
      if (c->saldo <= 0) {
        c->blocked = 1;
        safe_send(fd, "NO_SALDO\n");
      }
      db_update_saldo(db, c->nombre, c->saldo);
    }
    continue;
  }

cerrar:
  close(fd);
  pthread_mutex_lock(&mx);
  cli[idx].sock = 0;
  cli[idx].logged = 0;
  cli[idx].nombre[0] = '\0';
  pthread_mutex_unlock(&mx);
  banner();
  return NULL;
}

/* ---------- hilo consola ---------- */
/*----------------------------
 * Function: thr_console
 * ----------------------------
 * Lee comandos desde la consola del servidor y los reenvía.
 *
 * Arguments:
 *	arg: No usado.
 *
 * Return:
 *	Puntero NULL al finalizar el hilo.
 */
void *thr_console(void *arg) {
  (void)arg;
  char line[BUFFER_SIZE];
  while (fgets(line, sizeof line, stdin)) {
    line[strcspn(line, "\n")] = '\0';

    /* destino /A /B /C */
    if (!strcmp(line, "/A") || !strcmp(line, "/B") || !strcmp(line, "/C")) {
      srv_dest = toupper(line[1]);
      printf("[SERVER] Destino → %c\n", srv_dest);
      continue;
    }
    // /ALL  o /*  */
    if (!strcmp(line, "/ALL") || !strcmp(line, "/*")) {
      srv_dest = '*';
      puts("[SERVER] Destino → TODOS");
      continue;
    }
    /* /exit  (kick) */
    if (!strcmp(line, "/exit")) {
      pthread_mutex_lock(&mx);
      if (srv_dest == '*') {
        for (int i = 0; i < NUM_CLIENTES; i++)
          if (cli[i].sock)
            safe_send(cli[i].sock, "EXIT\n");
      } else {
        int idx = srv_dest - 'A';
        if (idx >= 0 && idx < NUM_CLIENTES && cli[idx].sock)
          safe_send(cli[idx].sock, "EXIT\n");
      }
      pthread_mutex_unlock(&mx);
      continue;
    }
    /* texto normal */
    pthread_mutex_lock(&mx);
    if (srv_dest == '*') {
      for (int i = 0; i < NUM_CLIENTES; i++)
        if (cli[i].sock)
          safe_send(cli[i].sock, line);
    } else {
      int idx = srv_dest - 'A';
      if (idx >= 0 && idx < NUM_CLIENTES && cli[idx].sock) {
        char msg[BUFFER_SIZE + 3];
        snprintf(msg, sizeof msg, "%c_%s", srv_dest, line);
        safe_send(cli[idx].sock, msg);
      }
    }
    pthread_mutex_unlock(&mx);
  }
  return NULL;
}

/* ---------- main ---------- */
/*----------------------------
 * Function: main
 * ----------------------------
 * Inicializa base de datos, socket de escucha y hilos del servidor.
 *
 * Arguments:
 *	Ninguno.
 *
 * Return:
 *	0 si finaliza normalmente, 1 si falla la conexión a DB.
 */
int main(void) {
  signal(SIGPIPE, SIG_IGN);
  signal(SIGINT, sigint_srv);

  /* conectar a MariaDB */
  const char *db_host = getenv("DB_HOST") ? getenv("DB_HOST") : "localhost";
  const char *db_user = getenv("DB_USER") ? getenv("DB_USER") : "default_user";
  const char *db_pass = getenv("DB_PASS") ? getenv("DB_PASS") : "default_pass";
  const char *db_name = getenv("DB_NAME") ? getenv("DB_NAME") : "chatdb";
  int db_port = getenv("DB_PORT") ? atoi(getenv("DB_PORT")) : 3306;

  db = db_connect(db_host, db_user, db_pass, db_name, db_port);
  if (!db) {
    fprintf(stderr, "No se pudo conectar a DB\n");
    return 1;
  }

  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof opt);
  struct sockaddr_in sa = {0};
  sa.sin_family = AF_INET;
  sa.sin_port = htons(PORT);
  sa.sin_addr.s_addr = INADDR_ANY;
  bind(srv, (void *)&sa, sizeof sa);
  listen(srv, MAX_CLIENTES);
  puts("Servidor listo.");
  banner();

  pthread_t hc;
  pthread_create(&hc, NULL, thr_console, NULL);

  while (running) {
    struct sockaddr_in ca;
    socklen_t l = sizeof ca;
    int cfd = accept(srv, (void *)&ca, &l);
    if (cfd < 0)
      continue;

    int idx = -1;
    pthread_mutex_lock(&mx);
    for (int i = 0; i < NUM_CLIENTES; i++)
      if (!cli[i].sock) {
        idx = i;
        break;
      }
    if (idx != -1) {
      cli[idx].sock = cfd;
      cli[idx].rol = 'A' + idx;
      cli[idx].logged = 0;
      /* ---> manda el rol al cliente justo al conectar */
      char rolemsg[16];
      snprintf(rolemsg, sizeof rolemsg, "ROLE %c\n", 'A' + idx);
      safe_send(cfd, rolemsg);
    }
    pthread_mutex_unlock(&mx);

    if (idx == -1) { /* lleno */
      safe_send(cfd, "SERVER_FULL\n");
      close(cfd);
      continue;
    }

    printf("Cliente conectado desde %s:%d (rol %c)\n", inet_ntoa(ca.sin_addr),
           ntohs(ca.sin_port), 'A' + idx);

    int *pp = malloc(sizeof(int));
    *pp = idx;
    pthread_t h;
    pthread_create(&h, NULL, thr_client, pp);
    pthread_detach(h);
  }
  close(srv);
  db_close(db);
  return 0;
}
