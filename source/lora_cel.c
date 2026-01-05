/*************************************
 * cliente_mariadb.c – Chat / TIFF / Login / Saldo
 *************************************/

#include <arpa/inet.h>
#include <ctype.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SERVER_IP (getenv("SERVER_IP") ? getenv("SERVER_IP") : "localhost")
#define SERVER_PORT 8080
#define BUFFER_SIZE 4096

volatile sig_atomic_t running = 1;

char my_role = '?';          /* A/B/C asignado por el servidor */
char current_dest = 'A';     /* /dest                          */
volatile int auth_state = 0; /* 0 = pendiente | 1 = OK | -1 = fallo */
int logged_in = 0;           /* cambia a 1 tras LOGIN_OK       */
long long saldo_cur = 0;     /* saldo actual                   */
int need_buy = 0;            /* 1 si servidor dijo NO_SALDO    */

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
/*----------------------------
 * Function: buf2file_show
 * ----------------------------
 * Guarda un buffer en disco y lo abre con termux-open.
 *
 * Arguments:
 *	o: Ruta de salida.
 *	b: Buffer con datos binarios.
 *	t: Tamaño del buffer en bytes.
 *
 * Return:
 *	No retorna valor.
 */
void buf2file_show(const char *o, const unsigned char *b, long t) {
  FILE *fp = fopen(o, "wb");
  if (!fp) {
    perror("fopen");
    return;
  }
  fwrite(b, 1, t, fp);
  fclose(fp);
  char cmd_cp[512];
  snprintf(cmd_cp, sizeof(cmd_cp), "cp %s ~/storage/downloads", o);
  system(cmd_cp);
  char cmd[256];
  snprintf(cmd, sizeof(cmd), "termux-open /storage/emulated/0/Downloads/%s", o);
  system(cmd);
  printf("Imagen guardada en descargas\n");
}

/* ---------- helpers de impresión ---------- */
/*----------------------------
 * Function: mostrar_linea
 * ----------------------------
 * Imprime una línea recibida y restablece el prompt.
 *
 * Arguments:
 *	s: Mensaje a mostrar.
 *
 * Return:
 *	No retorna valor.
 */
static void mostrar_linea(const char *s) {
  char tmp[BUFFER_SIZE + 1];
  strncpy(tmp, s, sizeof tmp);
  tmp[BUFFER_SIZE] = '\0';
  size_t l = strlen(tmp);
  if (l && tmp[l - 1] == '\n')
    tmp[l - 1] = '\0';
  printf("\n%s\nEnviar: ", tmp);
  fflush(stdout);
}
/*----------------------------
 * Function: bye_and_quit
 * ----------------------------
 * Muestra un mensaje y termina la ejecución del cliente.
 *
 * Arguments:
 *	msg: Mensaje de salida.
 *
 * Return:
 *	No retorna valor.
 */
static void bye_and_quit(const char *msg) {
  printf("\n< %s\n", msg);
  fflush(stdout);
  raise(SIGINT);
}

/* ---------- hilo recepción ---------- */
/*----------------------------
 * Function: thr_recv
 * ----------------------------
 * Hilo de recepción que procesa mensajes del servidor.
 *
 * Arguments:
 *	arg: Descriptor del socket.
 *
 * Return:
 *	Puntero NULL al finalizar el hilo.
 */
void *thr_recv(void *arg) {
  int fd = *(int *)arg;
  char buf[BUFFER_SIZE + 1];

  while (running) {
    int n = recv(fd, buf, BUFFER_SIZE, 0);
    if (n <= 0) {
      bye_and_quit("Servidor desconectado");
      break;
    }
    buf[n] = '\0';

    /* señales de control */
    if (!strncmp(buf, "EXIT", 4)) {
      bye_and_quit("El servidor solicitó desconexión");
      break;
    }
    if (!strncmp(buf, "SERVER_DOWN", 11)) {
      bye_and_quit("Servidor desconectado");
      break;
    }
    if (!strncmp(buf, "FAIL_COMM", 9)) {
      printf("\rEl mensaje ha fallado en enviarse\n");
      printf("Enviar: ");
      continue;
    }
    if (!strncmp(buf, "MSG_RESUME", 10)) {

      uint8_t pkt_id, tot_pkts;
      int tot_reenvios = 0;
      int n = sscanf(buf, "MSG_RESUME %hhu %hhu %d", &pkt_id, &tot_pkts,
                     &tot_reenvios);
      if (n == 3) {

        printf("\n--------- Resumen ---------\n");
        printf("\n ---Paquetes enviados: %u/%u (%.2f %%)\n", pkt_id, tot_pkts,
               ((float)pkt_id / (float)tot_pkts) * 100);
        printf(" ---Total de reenvios: %d\n", tot_reenvios);
        float fail_pkts = (float)tot_pkts - (float)pkt_id;
        printf(" ---Porcentaje de efectividad: %.2f %%",
               100 * (1 - (0.7 * (fail_pkts / (float)tot_pkts) +
                           0.3 * (tot_reenvios / (float)tot_pkts))));
        strcpy(buf, "");
      }
    }
    /* --- flujo de autenticación / saldo --- */
    char *second_line = strchr(buf, '\n');
    if (second_line != NULL) {
      second_line++;
    } else {
      second_line = "NOT_MESSAGE";
    }

    if (!strncmp(buf, "LOGIN_MENU", 10) ||
        !strncmp(second_line, "LOGIN_MENU", 10)) {
      printf("\n--- Digite la opción deseada ---\n1-Login\n2-Registrarse\n> ");
      fflush(stdout);
      continue;
    }
    if (!strncmp(buf, "LOGIN_OK", 8)) {
      sscanf(buf, "LOGIN_OK %lld", &saldo_cur);
      logged_in = 1;
      need_buy = 0;
      auth_state = 1;
      printf("\n[Login correcto] Saldo: %lld  (Rol %c)\n", saldo_cur, my_role);
      continue;
    }
    if (!strncmp(buf, "LOGIN_ERR", 9)) {
      auth_state = -1;
      printf("\n< Login falló. Usuario/contraseña inválidos.\n"
             "--- Digite la opción deseada ---\n"
             "1-Login\n2-Registrarse\n> ");
      fflush(stdout);
      continue; /* seguimos en modo autenticación */
    }

    if (!strncmp(buf, "REG_OK", 6)) {
      sscanf(buf, "REG_OK %lld", &saldo_cur);
      logged_in = 1;
      need_buy = 0;
      auth_state = 1;
      printf("\n[Registro correcto] Saldo inicial: %lld  (Rol %c)\n", saldo_cur,
             my_role);
      continue;
    }
    if (!strncmp(buf, "REG_ERR", 7)) {
      auth_state = -1;
      printf("\n< Registro falló. Usuario ya existe.\n"
             "--- Digite la opción deseada ---\n"
             "1-Login\n2-Registrarse\n> ");
      fflush(stdout);
      continue;
    }
    if (!strncmp(buf, "NO_SALDO", 8)) {
      need_buy = 1;
      mostrar_linea("< Sin saldo. Usa /buy <5|10|25|50|100>");
      continue;
    }
    if (!strncmp(buf, "BUY_MENU", 8)) {
      printf("\n¿Cuánto saldo comprar? (5/10/25/50/100): ");
      fflush(stdout);
      continue;
    }
    if (!strncmp(buf, "BUY_OK", 6)) {
      sscanf(buf, "BUY_OK %lld", &saldo_cur);
      if (saldo_cur > 0)
        need_buy = 0;
      printf("\n[Compra exitosa] Nuevo saldo: %lld\nEnviar: ", saldo_cur);
      fflush(stdout);
      continue;
    }
    if (!strncmp(buf, "SALDO_RESP", 10)) {
      sscanf(buf, "SALDO_RESP %lld", &saldo_cur);
      printf("\n[Saldo] %lld\nEnviar: ", saldo_cur);
      fflush(stdout);
      continue;
    }
    /* --- rol asignado --- */
    if (!strncmp(buf, "ROLE ", 5) && strncmp(second_line, "LOGIN_MENU", 10)) {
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
      long sz;
      char name[128];
      char *nl = memchr(buf, '\n', n);
      int hdr_len = nl ? (nl - buf) + 1 : n;
      if (sscanf(buf, "TIFF_INCOMING %ld %127s", &sz, name) == 2) {
        unsigned char *ibuf = malloc(sz);
        if (!ibuf)
          goto fin;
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
            goto fin;
          }
          rec += r;
        }
        char out[256];
        snprintf(out, sizeof out, "rec_%s", name);
        buf2file_show(out, ibuf, sz);
        free(ibuf);
      }
      printf("\nEnviar: ");
      fflush(stdout);
      continue;
    }

    /* --- texto normal (solo si ya está logueado) --- */
    if (logged_in)
      mostrar_linea(buf);
    /* Si no está logueado, ignoramos cualquier otra línea */
  }
fin:
  return NULL;
}

/* ---------- utilidades de entrada segura ---------- */
/*----------------------------
 * Function: ask
 * ----------------------------
 * Solicita entrada segura desde stdin con un prompt.
 *
 * Arguments:
 *	prompt: Texto a mostrar.
 *	out: Buffer de salida.
 *	max: Tamaño máximo del buffer.
 *
 * Return:
 *	No retorna valor.
 */
static void ask(const char *prompt, char *out, int max) {
  printf("%s", prompt);
  fflush(stdout);
  if (!fgets(out, max, stdin))
    out[0] = '\0';
  out[strcspn(out, "\n")] = '\0';
}

/* ---------- hilo envío ---------- */
/*----------------------------
 * Function: thr_send
 * ----------------------------
 * Hilo de envío que gestiona login y comandos del usuario.
 *
 * Arguments:
 *	arg: Descriptor del socket.
 *
 * Return:
 *	Puntero NULL al finalizar el hilo.
 */
void *thr_send(void *arg) {
  int fd = *(int *)arg;
  char line[BUFFER_SIZE];

  /* --- fase de login / registro --- */
  int in_auth = 1;
  while (in_auth && running) {
    if (!fgets(line, sizeof line, stdin))
      break;
    line[strcspn(line, "\n")] = '\0';

    if (!strcmp(line, "1")) {
      char user[64], pass[64];
      ask("Usuario: ", user, sizeof user);
      ask("Contraseña: ", pass, sizeof pass);
      char msg[256];
      snprintf(msg, sizeof msg, "LOGIN_REQ %s %s\n", user, pass);
      send(fd, msg, strlen(msg), 0);
      auth_state = 0; /* espera respuesta */
    } else if (!strcmp(line, "2")) {
      char user[64], pass[64];
      ask("Nuevo usuario: ", user, sizeof user);
      ask("Contraseña: ", pass, sizeof pass);
      char msg[256];
      snprintf(msg, sizeof msg, "REG_REQ %s %s\n", user, pass);
      send(fd, msg, strlen(msg), 0);
      auth_state = 0;
    } else {
      puts("Opción inválida (1 o 2).");
      continue;
    }

    /* Esperar respuesta del servidor */
    while (running && auth_state == 0)
      usleep(100000);

    if (auth_state == 1) { /* login OK → salimos del menú */
      in_auth = 0;
    } else if (auth_state == -1) {
      /* Falló: volver a mostrar menú (thr_recv ya lo imprimió) */
      continue;
    }
  }

  /* --- fase de chat normal --- */
  while (running) {
    printf("Enviar: ");
    fflush(stdout);
    if (!fgets(line, sizeof line, stdin))
      break;
    line[strcspn(line, "\n")] = '\0';

    /* /exit */
    if (!strcmp(line, "/exit")) {
      send(fd, "EXIT\n", 5, 0);
      printf("Saliendo…\n");
      raise(SIGINT);
      break;
    }

    /* /who */
    if (!strcmp(line, "/who")) {
      send(fd, "WHO\n", 4, 0);
      continue;
    }

    /* /saldo */
    if (!strcmp(line, "/saldo")) {
      send(fd, "SALDO_REQ\n", 10, 0);
      continue;
    }

    /* /buy N */
    if (!strncmp(line, "/buy ", 5)) {
      int qty = atoi(line + 5);
      if (qty > 0) {
        char msg[32];
        snprintf(msg, sizeof msg, "BUY_REQ %d\n", qty);
        send(fd, msg, strlen(msg), 0);
      } else
        puts("Cantidad inválida (debe ser > 0)");
      continue;
    }

    /* /dest X */
    if (!strncmp(line, "/dest ", 6)) {
      char d = toupper(line[6]);
      if (d == 'A' || d == 'B' || d == 'C') {
        current_dest = d;
        printf("Destino cambiado a %c\n", d);
      } else
        puts("Destino inválido (A, B o C)");
      continue;
    }

    /* send_tiff X file */

    /* bloquea si no tiene saldo positivo */
    if (need_buy && line[0] != '/') { /* permite /buy, /saldo, /who */
      puts("Sin saldo. /buy primero.");
      continue;
    }

    if (!strncmp(line, "send_tiff", 9)) {
      char dst, archivo[128];
      if (sscanf(line, "send_tiff %c %127s", &dst, archivo) == 2) {
        if (need_buy) {
          puts("Sin saldo. /buy primero.");
          continue;
        }
        long sz;
        unsigned char *ibuf = file2buf(archivo, &sz);
        if (!ibuf) {
          puts("No se pudo abrir el archivo");
          continue;
        }
        char head[256];
        snprintf(head, sizeof head, "TIFF_INCOMING %c %ld %s\n", dst, sz,
                 archivo);
        send(fd, head, strlen(head), 0);
        usleep(500000);
        long sent = 0;
        while (sent < sz) {
          int s = send(fd, ibuf + sent, sz - sent, 0);
          if (s <= 0)
            break;
          sent += s;
        }
        free(ibuf);
        continue;
      }
      puts("Uso: send_tiff <dest> <archivo>");
      continue;
    }

    /* texto normal */
    char tx[BUFFER_SIZE + 3];
    snprintf(tx, sizeof tx, "%c_%s", current_dest, line);
    send(fd, tx, strlen(tx), 0);
  }
  return NULL;
}

/* ---------- main ---------- */
/*----------------------------
 * Function: main
 * ----------------------------
 * Conecta al servidor y lanza los hilos de envío y recepción.
 *
 * Arguments:
 *	Ninguno.
 *
 * Return:
 *	0 si finaliza correctamente, 1 si falla la conexión.
 */
int main(void) {
  signal(SIGPIPE, SIG_IGN);

  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) {
    perror("socket");
    return 1;
  }

  struct sockaddr_in sa = {0};
  sa.sin_family = AF_INET;
  sa.sin_port = htons(SERVER_PORT);
  if (inet_pton(AF_INET, SERVER_IP, &sa.sin_addr) <= 0) {
    perror("inet_pton");
    close(s);
    return 1;
  }

  if (connect(s, (void *)&sa, sizeof sa) < 0) {
    perror("connect");
    close(s);
    return 1;
  }
  puts("Conectado.\n");

  int *p = malloc(sizeof(int));
  if (!p) {
    perror("malloc");
    close(s);
    return 1;
  }
  *p = s;

  pthread_t hRx, hTx;
  pthread_create(&hRx, NULL, thr_recv, p);
  pthread_create(&hTx, NULL, thr_send, p);

  pthread_join(hRx, NULL);
  pthread_join(hTx, NULL);

  free(p);
  close(s);
  return 0;
}
