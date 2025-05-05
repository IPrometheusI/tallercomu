/* db.c  – funciones concretas de acceso a MariaDB ********************/

#include "db.h"
#include <stdio.h>
#include <stdlib.h>

/*--------------------------------------------------------------------*/
MYSQL *db_connect(const char *host,
                  const char *user,
                  const char *pass,
                  const char *db,
                  unsigned int port)
{
    MYSQL *conn = mysql_init(NULL);
    if (!conn) {
        fprintf(stderr, "mysql_init() failed\n");
        return NULL;
    }

    if (!mysql_real_connect(conn, host, user, pass, db, port,
                            /*unix_socket=*/NULL, /*client_flag=*/0))
    {
        fprintf(stderr, "DB connect error: %s\n", mysql_error(conn));
        mysql_close(conn);
        return NULL;
    }
    /* Opcional: activar reconexión automática */
    my_bool reconnect = 1;
    mysql_options(conn, MYSQL_OPT_RECONNECT, &reconnect);

    return conn;
}

/*--------------------------------------------------------------------*/
int db_login(MYSQL *c, const char *nombre, const char *pass, long long *saldo)
{
    char q[256];
    snprintf(q, sizeof q,
             "SELECT saldo FROM usuario "
             "WHERE nombre='%s' AND contrasena='%s' LIMIT 1",
             nombre, pass);

    if (mysql_query(c, q)) {
        fprintf(stderr, "DB login query error: %s\n", mysql_error(c));
        return -1;
    }

    MYSQL_RES *res = mysql_store_result(c);
    if (!res) return -1;

    int rc;
    if (mysql_num_rows(res) == 1) {
        MYSQL_ROW row = mysql_fetch_row(res);
        *saldo = atoi(row[0]);
        rc = 0;      /* login OK */
    } else {
        rc = 1;      /* usuario o contraseña inválidos */
    }
    mysql_free_result(res);
    return rc;
}

/*--------------------------------------------------------------------*/
int db_register(MYSQL *c, const char *nombre, const char *pass, long long saldo)
{
    char q[256];
    snprintf(q, sizeof q,
             "INSERT INTO usuario(nombre, contrasena, saldo) "
             "VALUES('%s','%s',%lld)", nombre, pass, saldo);

    if (mysql_query(c, q)) {
        unsigned int err = mysql_errno(c);
        /* 1062 = entrada duplicada (PRIMARY KEY) */
        if (err == 1062) return 1062;
        fprintf(stderr, "DB register error: %s\n", mysql_error(c));
        return -1;
    }
    return 0;         /* registro OK */
}

/*--------------------------------------------------------------------*/
int db_update_saldo(MYSQL *c, const char *nombre, long long nuevoSaldo)
{
    char q[256];
    snprintf(q, sizeof q,
             "UPDATE usuario SET saldo=%lld WHERE nombre='%s'",
             nuevoSaldo, nombre);

    if (mysql_query(c, q)) {
        fprintf(stderr, "DB update saldo error: %s\n", mysql_error(c));
        return -1;
    }
    return 0;
}

/*--------------------------------------------------------------------*/
void db_close(MYSQL *c)
{
    if (c) mysql_close(c);
}
