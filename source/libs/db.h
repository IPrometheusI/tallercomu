/* db.h  –  API mínima para MariaDB **********************/

#ifndef DB_H
#define DB_H

#if defined(__has_include)
#if __has_include(<mysql/mysql.h>)
#include <mysql/mysql.h>
#elif __has_include(<mariadb/mysql.h>)
#include <mariadb/mysql.h>
#else
#error "MariaDB/MySQL headers not found. Install connector dev packages."
#endif
#else
#include <mysql/mysql.h>
#endif

/* --- Conexión ---------------------------------------- */
/* host: IP o DNS,  user / pass: credenciales,  db: "chatdb",  port: 3306 */
MYSQL *db_connect(const char *host, const char *user, const char *pass,
                  const char *db, unsigned int port);

/* --- Operaciones de usuario -------------------------- */
/* return 0 = OK, 1 = usuario/pass incorrectos, -1 = error DB */
int db_login(MYSQL *c, const char *nombre, const char *pass, long long *saldo);
/* return 0 = OK, 1062 = duplicado, -1 = error DB genérico */
int db_register(MYSQL *c, const char *nombre, const char *pass,
                long long saldo);
/* return 0 = OK, -1 = error DB */
int db_update_saldo(MYSQL *c, const char *nombre, long long nuevoSaldo);

/* --- Limpieza ---------------------------------------- */
void db_close(MYSQL *c);

#endif /* DB_H */
