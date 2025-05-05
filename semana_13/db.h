/* db.h  –  API mínima para MariaDB **********************/

#ifndef DB_H
#define DB_H

#include <mariadb/mysql.h>

/* --- Conexión ---------------------------------------- */
/* host: IP o DNS,  user / pass: credenciales,  db: "chatdb",  port: 3306 */
MYSQL *db_connect(const char *host,
                  const char *user,
                  const char *pass,
                  const char *db,
                  unsigned int port);

/* --- Operaciones de usuario -------------------------- */
/* return 0 = OK, 1 = usuario/pass incorrectos, -1 = error DB */
int  db_login   (MYSQL *c, const char *nombre, const char *pass, long long *saldo);
/* return 0 = OK, 1062 = duplicado, -1 = error DB genérico */
int  db_register(MYSQL *c, const char *nombre, const char *pass, long long saldo);
/* return 0 = OK, -1 = error DB */
int  db_update_saldo(MYSQL *c, const char *nombre, long long nuevoSaldo);

/* --- Limpieza ---------------------------------------- */
void db_close(MYSQL *c);

#endif /* DB_H */
