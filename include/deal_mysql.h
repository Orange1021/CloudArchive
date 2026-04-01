#ifndef _DEAL_MYSQL_H_
#define _DEAL_MYSQL_H_

#include <mysql/mysql.h>
#include <stddef.h>

#define SQL_MAX_LEN (4096)

void print_error(MYSQL *conn, const char *title);
MYSQL *msql_conn(char *user_name, char *passwd, char *db_name);
void msql_close(MYSQL *conn);
void process_result_test(MYSQL *conn, MYSQL_RES *res_set);
int process_result_one(MYSQL *conn, char *sql_cmd, char *buf);

// Safe SQL formatter: returns 0 on success, -1 on truncation/error.
int sql_snprintf_safe(char *buf, size_t buf_size, const char *fmt, ...);

#endif
