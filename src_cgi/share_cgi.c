#include "fcgi_config.h"
#include "fcgi_stdio.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cJSON.h"
#include "cfg.h"
#include "deal_mysql.h"
#include "md5.h"
#include "redis_op.h"
#include "redis_keys.h"
#include "util_cgi.h"

#define SHARE_JSON_MAX_BODY (32 * 1024)
#define SHARE_ID_MAX_LEN 64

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

static int is_valid_md5(const char *md5)
{
    int i = 0;
    if (md5 == NULL || strlen(md5) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!isxdigit((unsigned char)md5[i])) return 0;
    return 1;
}

static int is_safe_filename(const char *name)
{
    size_t i = 0;
    if (name == NULL || strlen(name) == 0 || strlen(name) >= FILE_NAME_LEN) return 0;
    for (i = 0; i < strlen(name); ++i)
        if (name[i] == '/' || name[i] == '\\' || name[i] == '\r' || name[i] == '\n') return 0;
    return 1;
}

static int is_valid_scope(const char *scope)
{
    return strcmp(scope, "public") == 0 || strcmp(scope, "link") == 0;
}

static int is_safe_share_id(const char *share_id)
{
    size_t i = 0;
    if (!share_id || strlen(share_id) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!isxdigit((unsigned char)share_id[i])) return 0;
    return 1;
}

static int is_safe_share_code(const char *code)
{
    size_t i = 0;
    if (!code || strlen(code) == 0 || strlen(code) > 16) return 0;
    for (i = 0; code[i] != '\0'; ++i)
        if (!(isalnum((unsigned char)code[i]) || code[i] == '_' || code[i] == '-')) return 0;
    return 1;
}

static int read_body(unsigned char **out, size_t *out_len, size_t max_len)
{
    char *cl = getenv("CONTENT_LENGTH");
    long len = 0;
    unsigned char *buf = NULL;
    size_t n = 0;

    if (cl) len = strtol(cl, NULL, 10);
    if (len < 0 || (size_t)len > max_len) return -1;

    buf = (unsigned char *)malloc((size_t)len + 1);
    if (!buf) return -1;

    if (len > 0) n = fread(buf, 1, (size_t)len, stdin);
    if (len > 0 && n != (size_t)len) { free(buf); return -1; }
    buf[n] = '\0';
    *out = buf;
    *out_len = n;
    return 0;
}

static void write_json(cJSON *root)
{
    char *out = cJSON_PrintUnformatted(root);
    printf("Content-Type: application/json\r\n\r\n");
    if (out) { printf("%s", out); free(out); }
}

static void write_code(int code, const char *msg)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "code", code);
    if (msg) cJSON_AddStringToObject(root, "msg", msg);
    write_json(root);
    cJSON_Delete(root);
}

static int get_js(cJSON *root, const char *k, char *out, size_t out_size)
{
    cJSON *n = cJSON_GetObjectItem(root, k);
    if (!n || !n->valuestring) return -1;
    if (strlen(n->valuestring) == 0 || strlen(n->valuestring) >= out_size) return -1;
    snprintf(out, out_size, "%s", n->valuestring);
    return 0;
}

static int esc(MYSQL *conn, const char *in, char *out, size_t out_size)
{
    if (out_size < strlen(in) * 2 + 1) return -1;
    mysql_real_escape_string(conn, out, in, strlen(in));
    return 0;
}

static void md5_hex(const char *in, char out[33])
{
    MD5_CTX ctx;
    unsigned char digest[16];
    int i = 0;
    MD5Init(&ctx);
    MD5Update(&ctx, (unsigned char *)in, strlen(in));
    MD5Final(&ctx, digest);
    for (i = 0; i < 16; ++i) snprintf(out + i * 2, 3, "%02x", digest[i]);
    out[32] = '\0';
}

static int parse_user_token(cJSON *root, char *user, char *token)
{
    return (get_js(root, "user", user, USER_NAME_LEN) == 0 && get_js(root, "token", token, TOKEN_LEN) == 0) ? 0 : -1;
}

static int user_owns_file(MYSQL *conn, const char *esc_user, const char *esc_md5, const char *esc_name)
{
    char sql[512] = {0};
    char tmp[64] = {0};
    if (sql_snprintf_safe(sql, sizeof(sql), "select id from user_file_list where user='%s' and md5='%s' and file_name='%s' limit 1", esc_user, esc_md5, esc_name) != 0) return 0;
    return process_result_one(conn, sql, tmp) == 0 ? 1 : 0;
}

static int attach_file_to_user(MYSQL *conn, const char *esc_user, const char *esc_md5, const char *esc_name)
{
    char sql[1024] = {0};
    char tmp[64] = {0};
    time_t now = time(NULL);
    char tbuf[32] = {0};

    if (sql_snprintf_safe(sql, sizeof(sql), "select id from user_file_list where user='%s' and md5='%s' and file_name='%s' limit 1", esc_user, esc_md5, esc_name) != 0) return -1;
    if (process_result_one(conn, sql, tmp) == 0) return 1;

    if (sql_snprintf_safe(sql, sizeof(sql), "update file_info set count=count+1 where md5='%s'", esc_md5) != 0) return -1;
    if (mysql_query(conn, sql) != 0) return -1;

    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", localtime(&now));
    if (sql_snprintf_safe(sql, sizeof(sql), "insert into user_file_list(user,md5,create_time,file_name,shared_status,pv) values('%s','%s','%s','%s',0,0)", esc_user, esc_md5, tbuf, esc_name) != 0) return -1;
    if (mysql_query(conn, sql) != 0) return -1;

    if (sql_snprintf_safe(sql, sizeof(sql), "select count from user_file_count where user='%s'", esc_user) != 0) return -1;
    if (process_result_one(conn, sql, tmp) == 0)
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "update user_file_count set count=%d where user='%s'", atoi(tmp) + 1, esc_user) != 0) return -1;
    }
    else
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "insert into user_file_count(user,count) values('%s',1)", esc_user) != 0) return -1;
    }

    return mysql_query(conn, sql) == 0 ? 0 : -1;
}

static redisContext *rank_redis_connect(void)
{
    return rop_connectdb_nopwd(redis_ip, redis_port);
}

static void rank_redis_zadd_public(const char *share_id, long pv)
{
    redisContext *r = NULL;
    redisReply *reply = NULL;
    if (!share_id || share_id[0] == '\0') return;

    r = rank_redis_connect();
    if (!r) return;

    reply = redisCommand(r, "ZADD %s %ld %s", FILE_PUBLIC_ZSET, pv, share_id);
    if (reply) freeReplyObject(reply);
    rop_disconnect(r);
}

static void rank_redis_zrem_public(const char *share_id)
{
    redisContext *r = NULL;
    redisReply *reply = NULL;
    if (!share_id || share_id[0] == '\0') return;

    r = rank_redis_connect();
    if (!r) return;

    reply = redisCommand(r, "ZREM %s %s", FILE_PUBLIC_ZSET, share_id);
    if (reply) freeReplyObject(reply);
    rop_disconnect(r);
}

static void rank_redis_remove_public_by_file(MYSQL *conn, const char *esc_user, const char *esc_md5, const char *esc_name)
{
    char sql[1024] = {0};
    redisContext *r = NULL;
    if (!conn) return;

    if (sql_snprintf_safe(sql, sizeof(sql),
                          "select share_id from share_record where owner='%s' and md5='%s' and file_name='%s' and scope='public'",
                          esc_user, esc_md5, esc_name) != 0)
    {
        return;
    }

    if (mysql_query(conn, sql) != 0) return;
    MYSQL_RES *res = mysql_store_result(conn);
    if (!res) return;

    r = rank_redis_connect();
    if (!r)
    {
        mysql_free_result(res);
        return;
    }

    MYSQL_ROW row = NULL;
    while ((row = mysql_fetch_row(res)) != NULL)
    {
        redisReply *reply = NULL;
        if (!row[0] || row[0][0] == '\0') continue;
        reply = redisCommand(r, "ZREM %s %s", FILE_PUBLIC_ZSET, row[0]);
        if (reply) freeReplyObject(reply);
    }

    mysql_free_result(res);
    rop_disconnect(r);
}

static void rank_redis_warmup_if_empty(MYSQL *conn)
{
    redisContext *r = NULL;
    redisReply *card_reply = NULL;
    MYSQL_RES *res = NULL;
    MYSQL_ROW row = NULL;
    char sql[1024] = {0};

    if (!conn) return;

    r = rank_redis_connect();
    if (!r) return;

    card_reply = redisCommand(r, "ZCARD %s", FILE_PUBLIC_ZSET);
    if (!card_reply || card_reply->type != REDIS_REPLY_INTEGER)
    {
        if (card_reply) freeReplyObject(card_reply);
        rop_disconnect(r);
        return;
    }
    if (card_reply->integer > 0)
    {
        freeReplyObject(card_reply);
        rop_disconnect(r);
        return;
    }
    freeReplyObject(card_reply);

    if (sql_snprintf_safe(sql, sizeof(sql), "select share_id,pv from share_record where scope='public' and status=1") != 0)
    {
        rop_disconnect(r);
        return;
    }
    if (mysql_query(conn, sql) != 0)
    {
        rop_disconnect(r);
        return;
    }
    res = mysql_store_result(conn);
    if (!res)
    {
        rop_disconnect(r);
        return;
    }

    while ((row = mysql_fetch_row(res)) != NULL)
    {
        redisReply *reply = NULL;
        long pv = 0;
        if (!row[0] || row[0][0] == '\0') continue;
        if (row[1]) pv = atol(row[1]);
        reply = redisCommand(r, "ZADD %s %ld %s", FILE_PUBLIC_ZSET, pv, row[0]);
        if (reply) freeReplyObject(reply);
    }

    mysql_free_result(res);
    rop_disconnect(r);
}

static void handle_create(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, md5[MD5_LEN] = {0}, filename[FILE_NAME_LEN] = {0};
    char scope[16] = "public", code[17] = {0};
    MYSQL *conn = NULL;
    char eu[USER_NAME_LEN * 2 + 1] = {0}, em[MD5_LEN * 2 + 1] = {0}, en[FILE_NAME_LEN * 2 + 1] = {0}, es[32] = {0}, ec[33] = {0};
    char sql[1024] = {0}, tmp[64] = {0};
    char share_id[33] = {0};
    char seed[512] = {0};
    struct timespec ts;

    if (!root || parse_user_token(root, user, token) != 0 || get_js(root, "md5", md5, sizeof(md5)) != 0 || get_js(root, "filename", filename, sizeof(filename)) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    cJSON *sc = cJSON_GetObjectItem(root, "scope");
    if (sc && sc->valuestring) snprintf(scope, sizeof(scope), "%s", sc->valuestring);
    cJSON *cd = cJSON_GetObjectItem(root, "code");
    if (cd && cd->valuestring) snprintf(code, sizeof(code), "%s", cd->valuestring);

    if (!is_valid_md5(md5) || !is_safe_filename(filename) || !is_valid_scope(scope))
    { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid md5/filename/scope"); return; }
    if (code[0] && !is_safe_share_code(code))
    { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid share code"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");
    mysql_autocommit(conn, 0);

    esc(conn, user, eu, sizeof(eu));
    esc(conn, md5, em, sizeof(em));
    esc(conn, filename, en, sizeof(en));
    esc(conn, scope, es, sizeof(es));
    esc(conn, code, ec, sizeof(ec));

    if (!user_owns_file(conn, eu, em, en)) goto FAIL;

    if (sql_snprintf_safe(sql, sizeof(sql), "select id from share_record where owner='%s' and md5='%s' and file_name='%s' and scope='%s' and status=1 limit 1", eu, em, en, es) != 0) goto FAIL;
    if (process_result_one(conn, sql, tmp) == 0)
    {
        mysql_commit(conn); mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root);
        write_code(HTTP_RESP_DEALFILE_EXIST, "share already exists"); return;
    }

    clock_gettime(CLOCK_REALTIME, &ts);
    snprintf(seed, sizeof(seed), "%.*s:%.*s:%.*s:%ld:%ld:%d:%d",
             96, user, 64, md5, 160, filename, (long)ts.tv_sec, (long)ts.tv_nsec, rand(), getpid());
    md5_hex(seed, share_id);
    if (strcmp(scope, "link") == 0 && code[0] == '\0')
    {
        snprintf(code, sizeof(code), "%.8s", share_id);
        esc(conn, code, ec, sizeof(ec));
    }

    if (sql_snprintf_safe(sql, sizeof(sql), "insert into share_record(share_id,owner,md5,file_name,scope,share_code,status,pv) values('%s','%s','%s','%s','%s','%s',1,0)", share_id, eu, em, en, es, ec) != 0) goto FAIL;
    if (mysql_query(conn, sql) != 0) goto FAIL;

    if (strcmp(scope, "public") == 0)
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "update user_file_list set shared_status=1 where user='%s' and md5='%s' and file_name='%s'", eu, em, en) != 0) goto FAIL;
        if (mysql_query(conn, sql) != 0) goto FAIL;
    }

    if (mysql_commit(conn) != 0) goto FAIL;

    if (strcmp(scope, "public") == 0)
    {
        rank_redis_zadd_public(share_id, 0);
    }

    mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root);

    cJSON *resp = cJSON_CreateObject();
    cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
    cJSON_AddStringToObject(resp, "share_id", share_id);
    cJSON_AddStringToObject(resp, "scope", scope);
    if (strcmp(scope, "link") == 0) cJSON_AddStringToObject(resp, "share_code", code);
    write_json(resp); cJSON_Delete(resp);
    return;
FAIL:
    mysql_rollback(conn); mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "share create fail");
}
static void handle_cancel(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, md5[MD5_LEN] = {0}, filename[FILE_NAME_LEN] = {0};
    char scope[16] = {0};
    MYSQL *conn = NULL;
    char eu[USER_NAME_LEN * 2 + 1] = {0}, em[MD5_LEN * 2 + 1] = {0}, en[FILE_NAME_LEN * 2 + 1] = {0}, es[32] = {0};
    char sql[1024] = {0};

    if (!root || parse_user_token(root, user, token) != 0 || get_js(root, "md5", md5, sizeof(md5)) != 0 || get_js(root, "filename", filename, sizeof(filename)) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    cJSON *sc = cJSON_GetObjectItem(root, "scope"); if (sc && sc->valuestring) snprintf(scope, sizeof(scope), "%s", sc->valuestring);

    if (!is_valid_md5(md5) || !is_safe_filename(filename)) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid md5/filename"); return; }
    if (scope[0] && !is_valid_scope(scope)) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid scope"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");
    mysql_autocommit(conn, 0);

    esc(conn, user, eu, sizeof(eu)); esc(conn, md5, em, sizeof(em)); esc(conn, filename, en, sizeof(en));

    if (scope[0])
    {
        esc(conn, scope, es, sizeof(es));
        if (sql_snprintf_safe(sql, sizeof(sql), "update share_record set status=0 where owner='%s' and md5='%s' and file_name='%s' and scope='%s' and status=1", eu, em, en, es) != 0) goto FAIL;
    }
    else
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "update share_record set status=0 where owner='%s' and md5='%s' and file_name='%s' and status=1", eu, em, en) != 0) goto FAIL;
    }
    if (mysql_query(conn, sql) != 0) goto FAIL;

    if (sql_snprintf_safe(sql, sizeof(sql), "select id from share_record where owner='%s' and md5='%s' and file_name='%s' and scope='public' and status=1 limit 1", eu, em, en) != 0) goto FAIL;
    char tmp[64] = {0};
    if (process_result_one(conn, sql, tmp) != 0)
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "update user_file_list set shared_status=0 where user='%s' and md5='%s' and file_name='%s'", eu, em, en) != 0) goto FAIL;
        mysql_query(conn, sql);
    }

    if (mysql_commit(conn) != 0) goto FAIL;
    if (scope[0] == '\0' || strcmp(scope, "public") == 0)
    {
        rank_redis_remove_public_by_file(conn, eu, em, en);
    }
    mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_OK, "ok"); return;
FAIL:
    mysql_rollback(conn); mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "cancel fail");
}

static void handle_list_public(int ranking, const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    int start = 0, count = 50;
    MYSQL *conn = NULL;
    char sql[2048] = {0};
    const char *order = ranking ? "s.pv desc" : "s.create_time desc";

    if (root)
    {
        cJSON *sn = cJSON_GetObjectItem(root, "start");
        cJSON *cn = cJSON_GetObjectItem(root, "count");
        if (sn) start = sn->valueint;
        if (cn) count = cn->valueint;
    }
    if (start < 0) start = 0;
    if (count <= 0 || count > 200) count = 50;

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");

    if (ranking)
    {
        redisContext *r = rank_redis_connect();
        cJSON *resp = cJSON_CreateObject();
        cJSON *arr = cJSON_CreateArray();
        int rcnt = 0;

        rank_redis_warmup_if_empty(conn);
        if (!r)
        {
            cJSON_Delete(arr);
            cJSON_Delete(resp);
            ranking = 0;
        }
        else
        {
            redisReply *reply = redisCommand(r, "ZREVRANGE %s %d %d WITHSCORES", FILE_PUBLIC_ZSET, start, start + count - 1);
            if (!reply || reply->type != REDIS_REPLY_ARRAY)
            {
                if (reply) freeReplyObject(reply);
                rop_disconnect(r);
                cJSON_Delete(arr);
                cJSON_Delete(resp);
                ranking = 0;
            }
            else
            {
                for (size_t i = 0; i + 1 < reply->elements; i += 2)
                {
                    const char *share_id = reply->element[i]->str;
                    const char *score_str = reply->element[i + 1]->str;
                    char esid[SHARE_ID_MAX_LEN * 2 + 1] = {0};
                    long pv = 0;

                    if (!share_id || share_id[0] == '\0') continue;
                    if (score_str) pv = atol(score_str);
                    esc(conn, share_id, esid, sizeof(esid));

                    if (sql_snprintf_safe(sql, sizeof(sql),
                                          "select s.owner,s.md5,s.file_name,s.create_time,f.url,f.size,f.type "
                                          "from share_record s join file_info f on s.md5=f.md5 "
                                          "where s.share_id='%s' and s.scope='public' and s.status=1 limit 1",
                                          esid) != 0)
                    {
                        continue;
                    }

                    if (mysql_query(conn, sql) != 0) continue;
                    MYSQL_RES *one = mysql_store_result(conn);
                    if (!one) continue;
                    MYSQL_ROW row = mysql_fetch_row(one);
                    if (!row)
                    {
                        mysql_free_result(one);
                        rank_redis_zrem_public(share_id);
                        continue;
                    }

                    cJSON *it = cJSON_CreateObject();
                    if (row[0]) cJSON_AddStringToObject(it, "user", row[0]);
                    if (row[1]) cJSON_AddStringToObject(it, "md5", row[1]);
                    if (row[2]) cJSON_AddStringToObject(it, "file_name", row[2]);
                    cJSON_AddNumberToObject(it, "pv", pv);
                    if (row[3]) cJSON_AddStringToObject(it, "create_time", row[3]);
                    if (row[4]) cJSON_AddStringToObject(it, "url", row[4]);
                    if (row[5]) cJSON_AddNumberToObject(it, "size", atol(row[5]));
                    if (row[6]) cJSON_AddStringToObject(it, "type", row[6]);
                    cJSON_AddNumberToObject(it, "share_status", 1);
                    cJSON_AddItemToArray(arr, it);
                    rcnt++;

                    mysql_free_result(one);
                }

                freeReplyObject(reply);
                rop_disconnect(r);

                cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
                cJSON_AddNumberToObject(resp, "count", rcnt);
                cJSON_AddItemToObject(resp, "files", arr);
                write_json(resp);
                cJSON_Delete(resp);
                mysql_close(conn);
                if (root) cJSON_Delete(root);
                return;
            }
        }
    }

    if (sql_snprintf_safe(sql, sizeof(sql),
                          "select s.owner,s.md5,s.file_name,s.pv,s.create_time,f.url,f.size,f.type "
                          "from share_record s join file_info f on s.md5=f.md5 "
                          "where s.scope='public' and s.status=1 order by %s limit %d,%d",
                          order, start, count) != 0)
    {
        mysql_close(conn); if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return;
    }

    if (mysql_query(conn, sql) != 0) { mysql_close(conn); if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "query fail"); return; }
    MYSQL_RES *res = mysql_store_result(conn);
    if (!res) { mysql_close(conn); if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "query fail"); return; }

    cJSON *resp = cJSON_CreateObject();
    cJSON *arr = cJSON_CreateArray();
    MYSQL_ROW row = NULL;
    int rcnt = 0;
    while ((row = mysql_fetch_row(res)) != NULL)
    {
        cJSON *it = cJSON_CreateObject();
        if (row[0]) cJSON_AddStringToObject(it, "user", row[0]);
        if (row[1]) cJSON_AddStringToObject(it, "md5", row[1]);
        if (row[2]) cJSON_AddStringToObject(it, "file_name", row[2]);
        if (row[3]) cJSON_AddNumberToObject(it, "pv", atol(row[3]));
        if (row[4]) cJSON_AddStringToObject(it, "create_time", row[4]);
        if (row[5]) cJSON_AddStringToObject(it, "url", row[5]);
        if (row[6]) cJSON_AddNumberToObject(it, "size", atol(row[6]));
        if (row[7]) cJSON_AddStringToObject(it, "type", row[7]);
        cJSON_AddNumberToObject(it, "share_status", 1);
        cJSON_AddItemToArray(arr, it);
        rcnt++;
    }

    cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
    cJSON_AddNumberToObject(resp, "count", rcnt);
    cJSON_AddItemToObject(resp, "files", arr);
    write_json(resp);
    cJSON_Delete(resp);

    mysql_free_result(res); mysql_close(conn); if (root) cJSON_Delete(root);
}

static void handle_save(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, md5[MD5_LEN] = {0}, filename[FILE_NAME_LEN] = {0}, owner[USER_NAME_LEN] = {0};
    MYSQL *conn = NULL;
    char eu[USER_NAME_LEN * 2 + 1] = {0}, em[MD5_LEN * 2 + 1] = {0}, en[FILE_NAME_LEN * 2 + 1] = {0}, eo[USER_NAME_LEN * 2 + 1] = {0};
    char sql[1024] = {0};

    if (!root || parse_user_token(root, user, token) != 0 || get_js(root, "md5", md5, sizeof(md5)) != 0 || get_js(root, "filename", filename, sizeof(filename)) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    cJSON *on = cJSON_GetObjectItem(root, "owner"); if (!on) on = cJSON_GetObjectItem(root, "file_owner"); if (on && on->valuestring) snprintf(owner, sizeof(owner), "%s", on->valuestring);

    if (!is_valid_md5(md5) || !is_safe_filename(filename)) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid md5/filename"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");
    mysql_autocommit(conn, 0);

    esc(conn, user, eu, sizeof(eu)); esc(conn, md5, em, sizeof(em)); esc(conn, filename, en, sizeof(en));
    if (owner[0]) esc(conn, owner, eo, sizeof(eo));

    if (owner[0])
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "select id from share_record where owner='%s' and md5='%s' and file_name='%s' and scope='public' and status=1 limit 1", eo, em, en) != 0) goto FAIL;
    }
    else
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "select id from share_record where md5='%s' and file_name='%s' and scope='public' and status=1 limit 1", em, en) != 0) goto FAIL;
    }
    char tmp[64] = {0};
    if (process_result_one(conn, sql, tmp) != 0) goto FAIL;

    int rc = attach_file_to_user(conn, eu, em, en);
    if (rc == 1)
    {
        mysql_commit(conn); mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FILE_EXIST, "file exists"); return;
    }
    if (rc != 0) goto FAIL;

    if (mysql_commit(conn) != 0) goto FAIL;
    mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_OK, "ok"); return;
FAIL:
    mysql_rollback(conn); mysql_autocommit(conn, 1); mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "save fail");
}

static void handle_resolve(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char share_id[64] = {0};
    char code[32] = {0};
    MYSQL *conn = NULL;
    char esid[128] = {0}, ecode[64] = {0};
    char sql[1024] = {0};

    if (!root || get_js(root, "share_id", share_id, sizeof(share_id)) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    cJSON *cn = cJSON_GetObjectItem(root, "code");
    if (cn && cn->valuestring) snprintf(code, sizeof(code), "%s", cn->valuestring);
    if (!is_safe_share_id(share_id) || (code[0] && !is_safe_share_code(code)))
    { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid share_id/code"); return; }

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");
    esc(conn, share_id, esid, sizeof(esid));
    if (code[0]) esc(conn, code, ecode, sizeof(ecode));

    if (code[0])
    {
        if (sql_snprintf_safe(sql, sizeof(sql),
                              "select s.share_id,s.owner,s.md5,s.file_name,s.scope,f.url,f.size,f.type "
                              "from share_record s join file_info f on s.md5=f.md5 "
                              "where s.share_id='%s' and s.status=1 and ((s.scope='public') or (s.scope='link' and s.share_code='%s')) limit 1",
                              esid, ecode) != 0)
        {
            mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return;
        }
    }
    else
    {
        if (sql_snprintf_safe(sql, sizeof(sql),
                              "select s.share_id,s.owner,s.md5,s.file_name,s.scope,f.url,f.size,f.type "
                              "from share_record s join file_info f on s.md5=f.md5 "
                              "where s.share_id='%s' and s.status=1 and s.scope='public' limit 1",
                              esid) != 0)
        {
            mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return;
        }
    }

    if (mysql_query(conn, sql) != 0) { mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "resolve fail"); return; }
    MYSQL_RES *res = mysql_store_result(conn);
    if (!res) { mysql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "resolve fail"); return; }
    MYSQL_ROW row = mysql_fetch_row(res);
    if (!row)
    {
        mysql_free_result(res);
        mysql_close(conn);
        cJSON_Delete(root);
        write_code(HTTP_RESP_FAIL, "share not found");
        return;
    }

    cJSON *resp = cJSON_CreateObject();
    cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
    if (row[0]) cJSON_AddStringToObject(resp, "share_id", row[0]);
    if (row[1]) cJSON_AddStringToObject(resp, "owner", row[1]);
    if (row[2]) cJSON_AddStringToObject(resp, "md5", row[2]);
    if (row[3]) cJSON_AddStringToObject(resp, "file_name", row[3]);
    if (row[4]) cJSON_AddStringToObject(resp, "scope", row[4]);
    if (row[5]) cJSON_AddStringToObject(resp, "url", row[5]);
    if (row[6]) cJSON_AddNumberToObject(resp, "size", atol(row[6]));
    if (row[7]) cJSON_AddStringToObject(resp, "type", row[7]);
    write_json(resp);
    cJSON_Delete(resp);

    mysql_free_result(res);
    mysql_close(conn);
    cJSON_Delete(root);
}

int main(void)
{
    read_cfg();
    srand((unsigned int)(time(NULL) ^ (unsigned int)getpid()));
    while (FCGI_Accept() >= 0)
    {
        char cmd[64] = {0};
        char *query = getenv("QUERY_STRING");
        unsigned char *body = NULL;
        size_t body_len = 0;

        if (query) query_parse_key_value(query, "cmd", cmd, NULL);
        if (read_body(&body, &body_len, SHARE_JSON_MAX_BODY) != 0)
        { write_code(HTTP_RESP_FAIL, "bad request"); continue; }

        if (strcmp(cmd, "create") == 0) handle_create(body);
        else if (strcmp(cmd, "cancel") == 0) handle_cancel(body);
        else if (strcmp(cmd, "list_public") == 0) handle_list_public(0, body);
        else if (strcmp(cmd, "ranking") == 0) handle_list_public(1, body);
        else if (strcmp(cmd, "save") == 0) handle_save(body);
        else if (strcmp(cmd, "resolve") == 0) handle_resolve(body);
        else write_code(HTTP_RESP_FAIL, "unsupported cmd");

        free(body);
    }
    return 0;
}
