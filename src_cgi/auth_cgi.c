#include "fcgi_config.h"
#include "fcgi_stdio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ctype.h>

#include "cfg.h"
#include "cJSON.h"
#include "deal_mysql.h"
#include "md5.h"
#include "redis_op.h"
#include "util_cgi.h"

#define AUTH_LOG_MODULE "cgi"
#define AUTH_LOG_PROC   "auth"

#define AUTH_MAX_BODY (8 * 1024)

static char mysql_user[128] = {0};
static char mysql_pwd[128] = {0};
static char mysql_db[128] = {0};
static char redis_ip[30] = {0};
static char redis_port[10] = {0};

static void read_cfg(void)
{
    get_cfg_value(CFG_PATH, "mysql", "user", mysql_user);
    get_cfg_value(CFG_PATH, "mysql", "password", mysql_pwd);
    get_cfg_value(CFG_PATH, "mysql", "database", mysql_db);
    get_cfg_value(CFG_PATH, "redis", "ip", redis_ip);
    get_cfg_value(CFG_PATH, "redis", "port", redis_port);
}

static void compute_md5_hex(const unsigned char *input, unsigned int input_len, char out_hex[33])
{
    MD5_CTX ctx;
    unsigned char digest[16];

    MD5Init(&ctx);
    MD5Update(&ctx, (unsigned char *)input, input_len);
    MD5Final(&ctx, digest);

    for (int i = 0; i < 16; ++i)
    {
        snprintf(out_hex + i * 2, 3, "%02x", digest[i]);
    }
    out_hex[32] = '\0';
}

static int is_md5_hex_32(const char *s)
{
    int i = 0;
    if (!s || strlen(s) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

static void fill_random_bytes(unsigned char *buf, size_t len)
{
    FILE *fp = fopen("/dev/urandom", "rb");
    if (fp)
    {
        size_t n = fread(buf, 1, len, fp);
        fclose(fp);
        if (n == len) return;
    }
    srand((unsigned int)(time(NULL) ^ (unsigned int)clock()));
    for (size_t i = 0; i < len; ++i) buf[i] = (unsigned char)(rand() % 256);
}

static int read_request_body(unsigned char **body, size_t *body_len, size_t max_len)
{
    char *content_length = getenv("CONTENT_LENGTH");
    long len = 0;

    if (content_length != NULL)
    {
        len = strtol(content_length, NULL, 10);
    }

    if (len < 0 || (size_t)len > max_len)
    {
        return -1;
    }

    unsigned char *buf = (unsigned char *)malloc((size_t)len + 1);
    if (buf == NULL)
    {
        return -1;
    }

    size_t n = 0;
    if (len > 0)
    {
        n = fread(buf, 1, (size_t)len, stdin);
    }
    if (len > 0 && n != (size_t)len)
    {
        free(buf);
        return -1;
    }
    buf[n] = '\0';

    *body = buf;
    *body_len = n;
    return 0;
}

static void write_json(cJSON *root)
{
    char *out = cJSON_PrintUnformatted(root);
    printf("Content-Type: application/json\r\n\r\n");
    if (out != NULL)
    {
        printf("%s", out);
        free(out);
    }
}

static void write_code_msg(int code, const char *msg)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "code", code);
    if (msg != NULL)
    {
        cJSON_AddStringToObject(root, "msg", msg);
    }
    write_json(root);
    cJSON_Delete(root);
}

static int get_json_string(cJSON *root, const char *key, char *out, size_t out_size)
{
    cJSON *node = cJSON_GetObjectItem(root, key);
    if (node == NULL || node->valuestring == NULL)
    {
        return -1;
    }

    size_t n = strlen(node->valuestring);
    if (n == 0 || n >= out_size)
    {
        return -1;
    }

    snprintf(out, out_size, "%s", node->valuestring);
    return 0;
}

static int gen_token(const char *user, char token_out[TOKEN_LEN])
{
    char seed[512] = {0};
    char md5_hex[33] = {0};
    unsigned char rbuf[16] = {0};

    fill_random_bytes(rbuf, sizeof(rbuf));
    snprintf(seed, sizeof(seed), "%s:%ld:%02x%02x%02x%02x%02x%02x%02x%02x",
             user, (long)time(NULL),
             rbuf[0], rbuf[1], rbuf[2], rbuf[3], rbuf[4], rbuf[5], rbuf[6], rbuf[7]);
    compute_md5_hex((const unsigned char *)seed, (unsigned int)strlen(seed), md5_hex);

    snprintf(token_out, TOKEN_LEN, "%s", md5_hex);
    return 0;
}

static int sql_escape(MYSQL *conn, const char *in, char *out, size_t out_size)
{
    unsigned long in_len = (unsigned long)strlen(in);
    if (out_size < in_len * 2 + 1)
    {
        return -1;
    }
    mysql_real_escape_string(conn, out, in, in_len);
    return 0;
}

static int check_login(const char *user, const char *pwd_md5)
{
    int ret = -1;
    MYSQL *conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (conn == NULL)
    {
        return -1;
    }

    mysql_query(conn, "set names utf8mb4");

    char esc_user[USER_NAME_LEN * 2 + 1] = {0};
    if (sql_escape(conn, user, esc_user, sizeof(esc_user)) != 0)
    {
        goto END;
    }

    char sql_cmd[SQL_MAX_LEN] = {0};
    if (sql_snprintf_safe(sql_cmd, sizeof(sql_cmd), "select password,salt from user_info where user_name='%s' limit 1", esc_user) != 0)
    {
        goto END;
    }

    if (mysql_query(conn, sql_cmd) != 0)
    {
        goto END;
    }

    MYSQL_RES *res = mysql_store_result(conn);
    if (res == NULL)
    {
        goto END;
    }

    MYSQL_ROW row = mysql_fetch_row(res);
    if (row == NULL || row[0] == NULL || row[1] == NULL)
    {
        mysql_free_result(res);
        goto END;
    }

    char salt_pwd[512] = {0};
    char calc[33] = {0};
    snprintf(salt_pwd, sizeof(salt_pwd), "%s%s", row[1], pwd_md5);
    compute_md5_hex((const unsigned char *)salt_pwd, (unsigned int)strlen(salt_pwd), calc);

    if (strcmp(calc, row[0]) == 0)
    {
        ret = 0;
    }

    mysql_free_result(res);

END:
    mysql_close(conn);
    return ret;
}

static int save_token(const char *user, const char *token)
{
    redisContext *redis_conn = rop_connectdb_nopwd(redis_ip, redis_port);
    if (redis_conn == NULL)
    {
        return -1;
    }

    int ret = rop_setex_string(redis_conn, (char *)user, 86400, (char *)token);
    rop_disconnect(redis_conn);
    return ret;
}

static void handle_login(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    if (root == NULL)
    {
        write_code_msg(HTTP_RESP_FAIL, "invalid json");
        return;
    }

    char user[USER_NAME_LEN] = {0};
    char pwd[PWD_LEN] = {0};

    if (get_json_string(root, "user", user, sizeof(user)) != 0 ||
        get_json_string(root, "pwd", pwd, sizeof(pwd)) != 0)
    {
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "invalid params");
        return;
    }

    if (!is_md5_hex_32(pwd))
    {
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "invalid password format");
        return;
    }

    if (check_login(user, pwd) != 0)
    {
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "login fail");
        return;
    }

    char token[TOKEN_LEN] = {0};
    gen_token(user, token);
    if (save_token(user, token) != 0)
    {
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "token save fail");
        return;
    }

    cJSON *resp = cJSON_CreateObject();
    cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
    cJSON_AddStringToObject(resp, "token", token);
    write_json(resp);

    cJSON_Delete(resp);
    cJSON_Delete(root);
}

static void make_salt(char salt_out[33])
{
    unsigned char raw[16] = {0};
    fill_random_bytes(raw, sizeof(raw));
    for (int i = 0; i < 16; ++i)
    {
        snprintf(salt_out + i * 2, 3, "%02x", raw[i]);
    }
    salt_out[32] = '\0';
}

static void handle_register(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    if (root == NULL)
    {
        write_code_msg(HTTP_RESP_FAIL, "invalid json");
        return;
    }

    char user[USER_NAME_LEN] = {0};
    char nick[USER_NAME_LEN] = {0};
    char pwd[PWD_LEN] = {0};
    char phone[USER_NAME_LEN] = {0};
    char email[USER_NAME_LEN] = {0};

    if (get_json_string(root, "userName", user, sizeof(user)) != 0 ||
        get_json_string(root, "nickName", nick, sizeof(nick)) != 0 ||
        get_json_string(root, "firstPwd", pwd, sizeof(pwd)) != 0 ||
        get_json_string(root, "phone", phone, sizeof(phone)) != 0 ||
        get_json_string(root, "email", email, sizeof(email)) != 0)
    {
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "invalid params");
        return;
    }

    if (!is_md5_hex_32(pwd))
    {
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "invalid password format");
        return;
    }

    MYSQL *conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (conn == NULL)
    {
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "db connect fail");
        return;
    }

    mysql_query(conn, "set names utf8mb4");

    char esc_user[USER_NAME_LEN * 2 + 1] = {0};
    char esc_nick[USER_NAME_LEN * 2 + 1] = {0};
    char esc_phone[USER_NAME_LEN * 2 + 1] = {0};
    char esc_email[USER_NAME_LEN * 2 + 1] = {0};

    if (sql_escape(conn, user, esc_user, sizeof(esc_user)) != 0 ||
        sql_escape(conn, nick, esc_nick, sizeof(esc_nick)) != 0 ||
        sql_escape(conn, phone, esc_phone, sizeof(esc_phone)) != 0 ||
        sql_escape(conn, email, esc_email, sizeof(esc_email)) != 0)
    {
        mysql_close(conn);
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "param too long");
        return;
    }

    char sql_cmd[SQL_MAX_LEN] = {0};

    if (sql_snprintf_safe(sql_cmd, sizeof(sql_cmd), "select id from user_info where user_name='%s' limit 1", esc_user) != 0)
    {
        mysql_close(conn);
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "sql too long");
        return;
    }
    if (process_result_one(conn, sql_cmd, NULL) == 2)
    {
        mysql_close(conn);
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_USER_EXIST, "user exists");
        return;
    }

    if (sql_snprintf_safe(sql_cmd, sizeof(sql_cmd), "select id from user_info where nick_name='%s' limit 1", esc_nick) != 0)
    {
        mysql_close(conn);
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "sql too long");
        return;
    }
    if (process_result_one(conn, sql_cmd, NULL) == 2)
    {
        mysql_close(conn);
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_NICK_EXIST, "nick exists");
        return;
    }

    char salt[33] = {0};
    char salted_hash[33] = {0};
    char salt_pwd[512] = {0};
    make_salt(salt);
    snprintf(salt_pwd, sizeof(salt_pwd), "%s%s", salt, pwd);
    compute_md5_hex((const unsigned char *)salt_pwd, (unsigned int)strlen(salt_pwd), salted_hash);

    time_t now = time(NULL);
    struct tm *lt = localtime(&now);
    char time_buf[32] = {0};
    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", lt);

    if (sql_snprintf_safe(sql_cmd, sizeof(sql_cmd),
                          "insert into user_info (user_name,nick_name,password,salt,phone,email,create_time) "
                          "values ('%s','%s','%s','%s','%s','%s','%s')",
                          esc_user, esc_nick, salted_hash, salt, esc_phone, esc_email, time_buf) != 0)
    {
        mysql_close(conn);
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "sql too long");
        return;
    }

    if (mysql_query(conn, sql_cmd) != 0)
    {
        mysql_close(conn);
        cJSON_Delete(root);
        write_code_msg(HTTP_RESP_FAIL, "register fail");
        return;
    }

    mysql_close(conn);
    cJSON_Delete(root);
    write_code_msg(HTTP_RESP_OK, "ok");
}

static int parse_user_token(const unsigned char *body, char *user, size_t user_sz, char *token, size_t token_sz)
{
    cJSON *root = cJSON_Parse((const char *)body);
    if (root == NULL)
    {
        return -1;
    }

    int ret = 0;
    if (get_json_string(root, "user", user, user_sz) != 0 ||
        get_json_string(root, "token", token, token_sz) != 0)
    {
        ret = -1;
    }

    cJSON_Delete(root);
    return ret;
}

static void handle_whoami(const unsigned char *body)
{
    char user[USER_NAME_LEN] = {0};
    char token[TOKEN_LEN] = {0};

    if (parse_user_token(body, user, sizeof(user), token, sizeof(token)) != 0)
    {
        write_code_msg(HTTP_RESP_FAIL, "invalid params");
        return;
    }

    if (verify_token(user, token) != 0)
    {
        write_code_msg(HTTP_RESP_TOKEN_ERR, "token invalid");
        return;
    }

    cJSON *resp = cJSON_CreateObject();
    cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
    cJSON_AddStringToObject(resp, "user", user);
    write_json(resp);
    cJSON_Delete(resp);
}

static void handle_logout(const unsigned char *body)
{
    char user[USER_NAME_LEN] = {0};
    char token[TOKEN_LEN] = {0};

    if (parse_user_token(body, user, sizeof(user), token, sizeof(token)) != 0)
    {
        write_code_msg(HTTP_RESP_FAIL, "invalid params");
        return;
    }

    if (verify_token(user, token) != 0)
    {
        write_code_msg(HTTP_RESP_TOKEN_ERR, "token invalid");
        return;
    }

    redisContext *redis_conn = rop_connectdb_nopwd(redis_ip, redis_port);
    if (redis_conn == NULL)
    {
        write_code_msg(HTTP_RESP_FAIL, "redis fail");
        return;
    }

    rop_del_key(redis_conn, user);
    rop_disconnect(redis_conn);

    write_code_msg(HTTP_RESP_OK, "ok");
}

int main(void)
{
    read_cfg();

    while (FCGI_Accept() >= 0)
    {
        char cmd[64] = {0};
        char *query = getenv("QUERY_STRING");
        if (query != NULL)
        {
            query_parse_key_value(query, "cmd", cmd, NULL);
        }

        unsigned char *body = NULL;
        size_t body_len = 0;
        if (read_request_body(&body, &body_len, AUTH_MAX_BODY) != 0)
        {
            write_code_msg(HTTP_RESP_FAIL, "bad request");
            continue;
        }

        if (strcmp(cmd, "login") == 0)
        {
            handle_login(body);
        }
        else if (strcmp(cmd, "register") == 0)
        {
            handle_register(body);
        }
        else if (strcmp(cmd, "whoami") == 0)
        {
            handle_whoami(body);
        }
        else if (strcmp(cmd, "logout") == 0)
        {
            handle_logout(body);
        }
        else
        {
            write_code_msg(HTTP_RESP_FAIL, "unknown cmd");
        }

        free(body);
    }

    return 0;
}
