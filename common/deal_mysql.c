#include "deal_mysql.h"

#include <mysql/mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "cfg.h"

void print_error(MYSQL *conn, const char *title)
{
    fprintf(stderr, "%s:\nError %u (%s)\n", title, mysql_errno(conn), mysql_error(conn));
}

MYSQL *msql_conn(char *user_name, char *passwd, char *db_name)
{
    MYSQL *conn = NULL;
    char mysql_host[128] = {0};

    if (get_cfg_value(CFG_PATH, "mysql", "ip", mysql_host) != 0)
    {
        strcpy(mysql_host, "localhost");
    }

    conn = mysql_init(NULL);
    if (conn == NULL)
    {
        fprintf(stderr, "mysql init failed\n");
        return NULL;
    }

    if (mysql_real_connect(conn, mysql_host, user_name, passwd, db_name, 0, NULL, 0) == NULL)
    {
        fprintf(stderr, "mysql connect failed: Error %u(%s)\n", mysql_errno(conn), mysql_error(conn));
        mysql_close(conn);
        return NULL;
    }

    return conn;
}

void process_result_test(MYSQL *conn, MYSQL_RES *res_set)
{
    MYSQL_ROW row;
    uint i;

    while ((row = mysql_fetch_row(res_set)) != NULL)
    {
        for (i = 0; i < mysql_num_fields(res_set); i++)
        {
            if (i > 0)
            {
                fputc('\t', stdout);
            }
            printf("%s", row[i] != NULL ? row[i] : "NULL");
        }
        fputc('\n', stdout);
    }

    if (mysql_errno(conn) != 0)
    {
        print_error(conn, "mysql_fetch_row failed");
    }
    else
    {
        printf("%lu rows returned\n", (ulong)mysql_num_rows(res_set));
    }
}

int process_result_one(MYSQL *conn, char *sql_cmd, char *buf)
{
    int ret = 0;
    MYSQL_RES *res_set = NULL;

    if (mysql_query(conn, sql_cmd) != 0)
    {
        print_error(conn, "mysql_query error");
        ret = -1;
        goto END;
    }

    res_set = mysql_store_result(conn);
    if (res_set == NULL)
    {
        print_error(conn, "mysql_store_result error");
        ret = -1;
        goto END;
    }

    ulong line = mysql_num_rows(res_set);
    if (line == 0)
    {
        ret = 1;
        if (buf)
        {
            strcpy(buf, "0");
        }
        goto END;
    }
    else if (line > 0 && buf == NULL)
    {
        ret = 2;
        goto END;
    }

    MYSQL_ROW row = mysql_fetch_row(res_set);
    if (row != NULL && row[0] != NULL)
    {
        strcpy(buf, row[0]);
    }

END:
    if (res_set != NULL)
    {
        mysql_free_result(res_set);
    }

    return ret;
}

int sql_snprintf_safe(char *buf, size_t buf_size, const char *fmt, ...)
{
    va_list ap;
    int n = 0;

    if (buf == NULL || fmt == NULL || buf_size == 0)
    {
        return -1;
    }

    va_start(ap, fmt);
    n = vsnprintf(buf, buf_size, fmt, ap);
    va_end(ap);

    if (n < 0 || (size_t)n >= buf_size)
    {
        buf[0] = '\0';
        return -1;
    }

    return 0;
}
