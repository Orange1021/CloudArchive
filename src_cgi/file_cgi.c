#include "fcgi_config.h"
#include "fcgi_stdio.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "cJSON.h"
#include "cfg.h"
#include "deal_mysql.h"
#include "fdfs_api.h"
#include "redis_keys.h"
#include "redis_op.h"
#include "util_cgi.h"

#define FILE_JSON_MAX_BODY (32 * 1024)
#define FILE_CHUNK_MAX_BODY (20 * 1024 * 1024)
#define CHUNK_TEMP_DIR "/tmp/chunks"
#define CHUNK_SESSION_TTL_SEC 86400
#define CHUNK_CLEANUP_INTERVAL_SEC 300
#define UPLOAD_LOCK_TTL_SEC 1800
#define UPLOAD_BUSY_MSG "upload in progress"

static char mysql_user[128] = {0};
static char mysql_pwd[128] = {0};
static char mysql_db[128] = {0};
static char redis_ip[30] = {0};
static char redis_port[10] = {0};
static char fdfs_cli_conf[256] = {0};
static time_t g_last_chunk_cleanup_ts = 0;

static void read_cfg(void)
{
    get_cfg_value(CFG_PATH, "mysql", "user", mysql_user);
    get_cfg_value(CFG_PATH, "mysql", "password", mysql_pwd);
    get_cfg_value(CFG_PATH, "mysql", "database", mysql_db);
    get_cfg_value(CFG_PATH, "redis", "ip", redis_ip);
    get_cfg_value(CFG_PATH, "redis", "port", redis_port);
    get_cfg_value(CFG_PATH, "dfs_path", "client", fdfs_cli_conf);
}

static int is_valid_md5(const char *md5)
{
    int i = 0;
    if (md5 == NULL || strlen(md5) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!isxdigit((unsigned char)md5[i])) return 0;
    return 1;
}

static int ends_with(const char *str, const char *suffix)
{
    size_t slen = 0, tlen = 0;
    if (!str || !suffix) return 0;
    slen = strlen(str);
    tlen = strlen(suffix);
    if (slen < tlen) return 0;
    return strcmp(str + slen - tlen, suffix) == 0;
}

static int remove_path_recursive(const char *path)
{
    struct stat st;
    DIR *dir = NULL;
    struct dirent *ent = NULL;
    char child[1024] = {0};

    if (!path || path[0] == '\0') return -1;
    if (lstat(path, &st) != 0) return (errno == ENOENT) ? 0 : -1;

    if (!S_ISDIR(st.st_mode))
    {
        if (unlink(path) != 0 && errno != ENOENT) return -1;
        return 0;
    }

    dir = opendir(path);
    if (!dir) return (errno == ENOENT) ? 0 : -1;

    while ((ent = readdir(dir)) != NULL)
    {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (snprintf(child, sizeof(child), "%s/%s", path, ent->d_name) >= (int)sizeof(child))
        {
            closedir(dir);
            return -1;
        }
        if (remove_path_recursive(child) != 0)
        {
            closedir(dir);
            return -1;
        }
    }
    closedir(dir);
    if (rmdir(path) != 0 && errno != ENOENT) return -1;
    return 0;
}

static int chunk_session_exists(redisContext *r, const char *md5)
{
    char key[128] = {0};
    if (!r || !is_valid_md5(md5)) return 0;
    if (snprintf(key, sizeof(key), "chunk:%s", md5) >= (int)sizeof(key)) return 0;
    return rop_is_key_exist(r, key) == 1 ? 1 : 0;
}

static int build_upload_lock_key(const char *md5, char *key, size_t key_size)
{
    if (!key || key_size == 0 || !is_valid_md5(md5)) return -1;
    if (snprintf(key, key_size, "upload_lock:%s", md5) >= (int)key_size) return -1;
    return 0;
}

static int refresh_upload_lock(redisContext *r, const char *md5, const char *user)
{
    char key[128] = {0};
    redisReply *reply = NULL;
    int ok = 0;

    if (!r || !user || user[0] == '\0') return -1;
    if (build_upload_lock_key(md5, key, sizeof(key)) != 0) return -1;

    reply = redisCommand(r, "GET %s", key);
    if (!reply) return -1;
    if (reply->type != REDIS_REPLY_STRING || !reply->str || strcmp(reply->str, user) != 0)
    {
        freeReplyObject(reply);
        return 0;
    }
    freeReplyObject(reply);

    reply = redisCommand(r, "EXPIRE %s %d", key, UPLOAD_LOCK_TTL_SEC);
    if (!reply) return -1;
    ok = (reply->type == REDIS_REPLY_INTEGER && reply->integer == 1) ? 1 : 0;
    freeReplyObject(reply);
    return ok;
}

static int ensure_upload_lock(redisContext *r, const char *md5, const char *user)
{
    char key[128] = {0};
    redisReply *reply = NULL;
    int rc = 0;

    if (!r || !user || user[0] == '\0') return -1;
    if (build_upload_lock_key(md5, key, sizeof(key)) != 0) return -1;

    reply = redisCommand(r, "SET %s %s NX EX %d", key, user, UPLOAD_LOCK_TTL_SEC);
    if (!reply) return -1;
    if (reply->type == REDIS_REPLY_STATUS && reply->str && strcasecmp(reply->str, "OK") == 0)
    {
        freeReplyObject(reply);
        return 1;
    }
    freeReplyObject(reply);

    rc = refresh_upload_lock(r, md5, user);
    if (rc == 1) return 1;
    if (rc == 0) return 0;
    return -1;
}

static void release_upload_lock(redisContext *r, const char *md5, const char *user)
{
    char key[128] = {0};
    redisReply *reply = NULL;

    if (!r || !user || user[0] == '\0') return;
    if (build_upload_lock_key(md5, key, sizeof(key)) != 0) return;

    reply = redisCommand(r,
                         "EVAL \"if redis.call('get', KEYS[1]) == ARGV[1] then return redis.call('del', KEYS[1]) else return 0 end\" 1 %s %s",
                         key, user);
    if (reply) freeReplyObject(reply);
}

static void cleanup_stale_chunk_temp(void)
{
    time_t now = time(NULL);
    DIR *dir = NULL;
    struct dirent *ent = NULL;
    redisContext *r = NULL;

    if (now <= 0) return;
    if (g_last_chunk_cleanup_ts != 0 && (now - g_last_chunk_cleanup_ts) < CHUNK_CLEANUP_INTERVAL_SEC) return;
    g_last_chunk_cleanup_ts = now;

    dir = opendir(CHUNK_TEMP_DIR);
    if (!dir) return;
    r = rop_connectdb_nopwd(redis_ip, redis_port);

    while ((ent = readdir(dir)) != NULL)
    {
        struct stat st;
        char path[1024] = {0};

        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (snprintf(path, sizeof(path), "%s/%s", CHUNK_TEMP_DIR, ent->d_name) >= (int)sizeof(path)) continue;
        if (lstat(path, &st) != 0) continue;
        if (difftime(now, st.st_mtime) < CHUNK_SESSION_TTL_SEC) continue;

        if (S_ISDIR(st.st_mode))
        {
            if (!is_valid_md5(ent->d_name)) continue;
            if (chunk_session_exists(r, ent->d_name)) continue;
            remove_path_recursive(path);
            continue;
        }

        if (S_ISREG(st.st_mode) && ends_with(ent->d_name, ".merge"))
            unlink(path);
    }

    if (r) rop_disconnect(r);
    closedir(dir);
}

static int is_safe_filename(const char *name)
{
    size_t i = 0;
    if (name == NULL || strlen(name) == 0 || strlen(name) >= FILE_NAME_LEN) return 0;
    for (i = 0; i < strlen(name); ++i)
        if (name[i] == '/' || name[i] == '\\' || name[i] == '\r' || name[i] == '\n') return 0;
    return 1;
}

static int is_safe_fileid(const char *fileid)
{
    size_t i = 0;
    if (fileid == NULL || fileid[0] == '\0') return 0;
    for (i = 0; fileid[i] != '\0'; ++i)
    {
        char c = fileid[i];
        if (!(isalnum((unsigned char)c) || c == '/' || c == '_' || c == '-' || c == '.'))
            return 0;
    }
    return 1;
}

static int remove_storage_file(const char *fileid)
{
    if (!is_safe_fileid(fileid))
    {
        return -1;
    }
    return fdfs_delete_file(fileid, fdfs_cli_conf) == 0 ? 0 : -1;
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

static int get_js(cJSON *root, const char *key, char *out, size_t out_size)
{
    cJSON *n = cJSON_GetObjectItem(root, key);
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

static int parse_user_token(cJSON *root, char *user, char *token)
{
    return (get_js(root, "user", user, USER_NAME_LEN) == 0 && get_js(root, "token", token, TOKEN_LEN) == 0) ? 0 : -1;
}

static int parse_file_action(cJSON *root, char *user, char *token, char *md5, char *filename)
{
    cJSON *fn = NULL;
    if (parse_user_token(root, user, token) != 0 || get_js(root, "md5", md5, MD5_LEN) != 0) return -1;
    fn = cJSON_GetObjectItem(root, "filename");
    if (!fn) fn = cJSON_GetObjectItem(root, "fileName");
    if (!fn || !fn->valuestring) return -1;
    snprintf(filename, FILE_NAME_LEN, "%s", fn->valuestring);
    if (!is_valid_md5(md5) || !is_safe_filename(filename)) return -1;
    return 0;
}

static int uploaded_contains(const char *uploaded, int idx)
{
    char tmp[2048] = {0};
    char *save_ptr = NULL;
    char *tok = NULL;
    if (!uploaded || uploaded[0] == '\0') return 0;
    snprintf(tmp, sizeof(tmp), "%s", uploaded);
    tok = strtok_r(tmp, ",", &save_ptr);
    while (tok)
    {
        if (atoi(tok) == idx) return 1;
        tok = strtok_r(NULL, ",", &save_ptr);
    }
    return 0;
}

static int upsert_user_count(MYSQL *conn, const char *esc_user)
{
    char sql[512] = {0};
    char tmp[64] = {0};
    int rc = 0;
    if (sql_snprintf_safe(sql, sizeof(sql), "select count from user_file_count where user='%s'", esc_user) != 0) return -1;
    rc = process_result_one(conn, sql, tmp);
    if (rc == 1)
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "insert into user_file_count(user,count) values('%s',1)", esc_user) != 0) return -1;
    }
    else if (rc == 0)
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "update user_file_count set count=%d where user='%s'", atoi(tmp) + 1, esc_user) != 0) return -1;
    }
    else
        return -1;
    return mysql_query(conn, sql) == 0 ? 0 : -1;
}

static int attach_file_to_user(const char *user, const char *md5, const char *filename)
{
    MYSQL *conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    char eu[USER_NAME_LEN * 2 + 1] = {0};
    char em[MD5_LEN * 2 + 1] = {0};
    char en[FILE_NAME_LEN * 2 + 1] = {0};
    char sql[1024] = {0};
    char tmp[64] = {0};
    time_t now = 0;
    char tbuf[32] = {0};

    if (!conn) return -1;
    mysql_query(conn, "set names utf8mb4");
    mysql_autocommit(conn, 0);
    esc(conn, user, eu, sizeof(eu));
    esc(conn, md5, em, sizeof(em));
    esc(conn, filename, en, sizeof(en));

    if (sql_snprintf_safe(sql, sizeof(sql), "select id from file_info where md5='%s' limit 1", em) != 0) goto FAIL;
    if (process_result_one(conn, sql, tmp) != 0) goto FAIL;

    if (sql_snprintf_safe(sql, sizeof(sql), "select id from user_file_list where user='%s' and md5='%s' and file_name='%s' limit 1", eu, em, en) != 0) goto FAIL;
    if (process_result_one(conn, sql, tmp) == 0)
    {
        mysql_commit(conn); mysql_autocommit(conn, 1); msql_close(conn); return 1;
    }

    if (sql_snprintf_safe(sql, sizeof(sql), "update file_info set count=count+1 where md5='%s'", em) != 0) goto FAIL;
    if (mysql_query(conn, sql) != 0) goto FAIL;

    now = time(NULL);
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", localtime(&now));
    if (sql_snprintf_safe(sql, sizeof(sql), "insert into user_file_list(user,md5,create_time,file_name,shared_status,pv) values('%s','%s','%s','%s',0,0)", eu, em, tbuf, en) != 0) goto FAIL;
    if (mysql_query(conn, sql) != 0) goto FAIL;
    if (upsert_user_count(conn, eu) != 0) goto FAIL;

    if (mysql_commit(conn) != 0) goto FAIL;
    mysql_autocommit(conn, 1); msql_close(conn); return 0;
FAIL:
    mysql_rollback(conn); mysql_autocommit(conn, 1); msql_close(conn); return -1;
}

static int save_uploaded_fileinfo(const char *user, const char *filename, const char *md5, long fsize, const char *fileid)
{
    MYSQL *conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    char eu[USER_NAME_LEN * 2 + 1] = {0}, em[MD5_LEN * 2 + 1] = {0}, en[FILE_NAME_LEN * 2 + 1] = {0};
    char efid[TEMP_BUF_MAX_LEN * 2 + 1] = {0}, eurl[FILE_URL_LEN * 2 + 1] = {0};
    char suffix[SUFFIX_LEN] = {0}, esuf[SUFFIX_LEN * 2 + 1] = {0};
    char sql[1024] = {0}, tmp[64] = {0};
    char url[FILE_URL_LEN] = {0};
    time_t now = 0;
    char tbuf[32] = {0};

    if (!conn) return -1;
    mysql_query(conn, "set names utf8mb4");
    mysql_autocommit(conn, 0);

    if (fileid[0] == '/')
    {
        snprintf(url, sizeof(url), "%s", fileid);
    }
    else
    {
        snprintf(url, sizeof(url), "/%s", fileid);
    }
    get_file_suffix(filename, suffix);

    esc(conn, user, eu, sizeof(eu));
    esc(conn, md5, em, sizeof(em));
    esc(conn, filename, en, sizeof(en));
    esc(conn, fileid, efid, sizeof(efid));
    esc(conn, url, eurl, sizeof(eurl));
    esc(conn, suffix, esuf, sizeof(esuf));

    if (sql_snprintf_safe(sql, sizeof(sql), "select id from user_file_list where user='%s' and md5='%s' and file_name='%s' limit 1", eu, em, en) != 0) goto FAIL;
    if (process_result_one(conn, sql, tmp) == 0)
    {
        mysql_commit(conn); mysql_autocommit(conn, 1); msql_close(conn); return 0;
    }

    if (sql_snprintf_safe(sql, sizeof(sql), "insert into file_info(md5,file_id,url,size,type,count) values('%s','%s','%s','%ld','%s',1) on duplicate key update count=count+1", em, efid, eurl, fsize, esuf) != 0) goto FAIL;
    if (mysql_query(conn, sql) != 0) goto FAIL;

    now = time(NULL);
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", localtime(&now));
    if (sql_snprintf_safe(sql, sizeof(sql), "insert into user_file_list(user,md5,create_time,file_name,shared_status,pv) values('%s','%s','%s','%s',0,0)", eu, em, tbuf, en) != 0) goto FAIL;
    if (mysql_query(conn, sql) != 0) goto FAIL;
    if (upsert_user_count(conn, eu) != 0) goto FAIL;

    if (mysql_commit(conn) != 0) goto FAIL;
    mysql_autocommit(conn, 1); msql_close(conn); return 0;
FAIL:
    mysql_rollback(conn); mysql_autocommit(conn, 1); msql_close(conn); return -1;
}

static void rank_redis_zrem_public(const char *share_id)
{
    redisContext *r = NULL;
    redisReply *reply = NULL;
    if (!share_id || share_id[0] == '\0') return;

    r = rop_connectdb_nopwd(redis_ip, redis_port);
    if (!r) return;

    reply = redisCommand(r, "ZREM %s %s", FILE_PUBLIC_ZSET, share_id);
    if (reply) freeReplyObject(reply);
    rop_disconnect(r);
}

static void rank_redis_zincr_public(const char *share_id)
{
    redisContext *r = NULL;
    redisReply *reply = NULL;
    if (!share_id || share_id[0] == '\0') return;

    r = rop_connectdb_nopwd(redis_ip, redis_port);
    if (!r) return;

    reply = redisCommand(r, "ZINCRBY %s 1 %s", FILE_PUBLIC_ZSET, share_id);
    if (reply) freeReplyObject(reply);
    rop_disconnect(r);
}

static int collect_public_share_ids_for_file(MYSQL *conn, const char *esc_user, const char *esc_md5, const char *esc_name,
                                             char ids[][65], int max_ids)
{
    char sql[1024] = {0};
    int n = 0;
    if (!conn || !ids || max_ids <= 0) return 0;

    if (sql_snprintf_safe(sql, sizeof(sql),
                          "select share_id from share_record where owner='%s' and md5='%s' and file_name='%s' and scope='public' and status=1",
                          esc_user, esc_md5, esc_name) != 0)
    {
        return 0;
    }
    if (mysql_query(conn, sql) != 0) return 0;

    MYSQL_RES *res = mysql_store_result(conn);
    if (!res) return 0;
    MYSQL_ROW row = NULL;
    while ((row = mysql_fetch_row(res)) != NULL && n < max_ids)
    {
        if (!row[0] || row[0][0] == '\0') continue;
        snprintf(ids[n], 65, "%s", row[0]);
        n++;
    }
    mysql_free_result(res);
    return n;
}
static void handle_list(const unsigned char *body, const char *order)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0};
    cJSON *sn = NULL, *cn = NULL;
    int start = 0, count = 0;
    MYSQL *conn = NULL;
    char eu[USER_NAME_LEN * 2 + 1] = {0}, sql[1024] = {0}, tmp[64] = {0};
    long total = 0;
    const char *ord = "";

    if (!root || parse_user_token(root, user, token) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    sn = cJSON_GetObjectItem(root, "start"); cn = cJSON_GetObjectItem(root, "count");
    if (!sn || !cn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "missing start/count"); return; }
    start = sn->valueint; count = cn->valueint;
    if (start < 0 || count <= 0 || count > 200) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid start/count"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");
    esc(conn, user, eu, sizeof(eu));

    if (sql_snprintf_safe(sql, sizeof(sql), "select count from user_file_count where user='%s'", eu) != 0)
    {
        msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return;
    }
    if (process_result_one(conn, sql, tmp) == 0) total = atol(tmp);

    if (order && strcmp(order, "pvasc") == 0) ord = " order by u.pv asc ";
    else if (order && strcmp(order, "pvdesc") == 0) ord = " order by u.pv desc ";

    if (sql_snprintf_safe(sql, sizeof(sql),
                          "select u.user,u.md5,u.create_time,u.file_name,u.shared_status,u.pv,"
                          "case when u.shared_status=1 then f.url else '' end as url,"
                          "f.size,f.type "
                          "from user_file_list u join file_info f on u.md5=f.md5 where u.user='%s' %s limit %d,%d",
                          eu, ord, start, count) != 0)
    {
        msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return;
    }
    if (mysql_query(conn, sql) != 0) { msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "query fail"); return; }

    MYSQL_RES *res = mysql_store_result(conn);
    if (!res) { msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "query fail"); return; }

    cJSON *resp = cJSON_CreateObject();
    cJSON *arr = cJSON_CreateArray();
    MYSQL_ROW row = NULL;
    int rcnt = 0;
    while ((row = mysql_fetch_row(res)) != NULL)
    {
        cJSON *it = cJSON_CreateObject();
        if (row[0]) cJSON_AddStringToObject(it, "user", row[0]);
        if (row[1]) cJSON_AddStringToObject(it, "md5", row[1]);
        if (row[2]) cJSON_AddStringToObject(it, "create_time", row[2]);
        if (row[3]) cJSON_AddStringToObject(it, "file_name", row[3]);
        if (row[4]) cJSON_AddNumberToObject(it, "share_status", atoi(row[4]));
        if (row[5]) cJSON_AddNumberToObject(it, "pv", atol(row[5]));
        if (row[6]) cJSON_AddStringToObject(it, "url", row[6]);
        if (row[7]) cJSON_AddNumberToObject(it, "size", atol(row[7]));
        if (row[8]) cJSON_AddStringToObject(it, "type", row[8]);
        cJSON_AddItemToArray(arr, it); rcnt++;
    }
    cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
    cJSON_AddNumberToObject(resp, "count", rcnt);
    cJSON_AddNumberToObject(resp, "total", total);
    cJSON_AddItemToObject(resp, "files", arr);
    write_json(resp);
    cJSON_Delete(resp);

    mysql_free_result(res); msql_close(conn); cJSON_Delete(root);
}

static void handle_delete(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, md5[MD5_LEN] = {0}, filename[FILE_NAME_LEN] = {0};
    MYSQL *conn = NULL;
    char eu[USER_NAME_LEN * 2 + 1] = {0}, em[MD5_LEN * 2 + 1] = {0}, en[FILE_NAME_LEN * 2 + 1] = {0};
    char sql[1024] = {0}, tmp[64] = {0};
    int count = 0;
    char fileid[512] = {0};
    char rank_share_ids[32][65];
    int rank_share_cnt = 0;

    if (!root || parse_file_action(root, user, token, md5, filename) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");
    mysql_autocommit(conn, 0);
    esc(conn, user, eu, sizeof(eu)); esc(conn, md5, em, sizeof(em)); esc(conn, filename, en, sizeof(en));
    rank_share_cnt = collect_public_share_ids_for_file(conn, eu, em, en, rank_share_ids, 32);

    if (sql_snprintf_safe(sql, sizeof(sql), "delete from user_file_list where user='%s' and md5='%s' and file_name='%s'", eu, em, en) != 0) goto FAIL;
    if (mysql_query(conn, sql) != 0 || mysql_affected_rows(conn) <= 0) goto FAIL;

    if (sql_snprintf_safe(sql, sizeof(sql), "update user_file_count set count=case when count>0 then count-1 else 0 end where user='%s'", eu) != 0) goto FAIL;
    mysql_query(conn, sql);

    if (sql_snprintf_safe(sql, sizeof(sql), "update share_record set status=0 where owner='%s' and md5='%s' and file_name='%s' and status=1", eu, em, en) != 0) goto FAIL;
    mysql_query(conn, sql);

    if (sql_snprintf_safe(sql, sizeof(sql), "select count from file_info where md5='%s'", em) != 0) goto FAIL;
    if (process_result_one(conn, sql, tmp) != 0) goto FAIL;
    count = atoi(tmp);
    if (count > 1)
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "update file_info set count=count-1 where md5='%s'", em) != 0) goto FAIL;
        if (mysql_query(conn, sql) != 0) goto FAIL;
    }
    else
    {
        if (sql_snprintf_safe(sql, sizeof(sql), "select file_id from file_info where md5='%s'", em) != 0) goto FAIL;
        if (process_result_one(conn, sql, fileid) != 0) goto FAIL;
        if (remove_storage_file(fileid) != 0) goto FAIL;

        if (sql_snprintf_safe(sql, sizeof(sql), "delete from file_info where md5='%s'", em) != 0) goto FAIL;
        if (mysql_query(conn, sql) != 0) goto FAIL;
    }

    if (mysql_commit(conn) != 0) goto FAIL;
    for (int i = 0; i < rank_share_cnt; ++i)
    {
        rank_redis_zrem_public(rank_share_ids[i]);
    }
    mysql_autocommit(conn, 1); msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_OK, "ok"); return;
FAIL:
    mysql_rollback(conn); mysql_autocommit(conn, 1); msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "delete fail");
}

static void handle_md5_check(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, md5[MD5_LEN] = {0}, filename[FILE_NAME_LEN] = {0};
    cJSON *fn = NULL;
    int rc = 0;

    if (!root || parse_user_token(root, user, token) != 0 || get_js(root, "md5", md5, sizeof(md5)) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    fn = cJSON_GetObjectItem(root, "fileName"); if (!fn) fn = cJSON_GetObjectItem(root, "filename");
    if (!fn || !fn->valuestring) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "missing filename"); return; }
    snprintf(filename, sizeof(filename), "%s", fn->valuestring);

    if (!is_valid_md5(md5) || !is_safe_filename(filename)) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid md5/filename"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    rc = attach_file_to_user(user, md5, filename);
    cJSON_Delete(root);
    if (rc == 0) write_code(HTTP_RESP_OK, "ok");
    else if (rc == 1) write_code(HTTP_RESP_FILE_EXIST, "file exists");
    else write_code(HTTP_RESP_FAIL, "md5 check fail");
}

static void handle_chunk_init(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, filename[FILE_NAME_LEN] = {0}, md5[MD5_LEN] = {0};
    cJSON *sz = NULL, *cc = NULL;
    long size = 0;
    int chunk_count = 0;
    int lock_rc = 0;
    redisContext *r = NULL;
    char key[512] = {0}, old_user[USER_NAME_LEN] = {0}, uploaded[2048] = {0}, sbuf[64] = {0}, cbuf[32] = {0}, dir[512] = {0};

    if (!root || parse_user_token(root, user, token) != 0 || get_js(root, "filename", filename, sizeof(filename)) != 0 || get_js(root, "md5", md5, sizeof(md5)) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    sz = cJSON_GetObjectItem(root, "size"); cc = cJSON_GetObjectItem(root, "chunkCount");
    if (!sz || !cc) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "missing size/chunkCount"); return; }
    size = (long)sz->valuedouble; chunk_count = cc->valueint;
    if (!is_valid_md5(md5) || !is_safe_filename(filename) || size < 0 || chunk_count <= 0 || chunk_count > 10000)
    { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid chunk meta"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    mkdir(CHUNK_TEMP_DIR, 0755);
    r = rop_connectdb_nopwd(redis_ip, redis_port);
    if (!r) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "redis connect fail"); return; }
    lock_rc = ensure_upload_lock(r, md5, user);
    if (lock_rc == 0) { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, UPLOAD_BUSY_MSG); return; }
    if (lock_rc < 0) { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "redis lock fail"); return; }

    snprintf(key, sizeof(key), "chunk:%s", md5);
    if (rop_is_key_exist(r, key) == 1)
    {
        redisReply *reply = NULL;
        rop_hash_get(r, key, "user", old_user);
        rop_hash_get(r, key, "uploaded", uploaded);
        if (old_user[0] && strcmp(old_user, user) != 0)
        {
            rop_del_key(r, key);
            snprintf(dir, sizeof(dir), "%s/%s", CHUNK_TEMP_DIR, md5);
            remove_path_recursive(dir);
            uploaded[0] = '\0';
        }
        else
        {
            int saved_chunk_count = 0;
            reply = redisCommand(r, "EXPIRE %s %d", key, CHUNK_SESSION_TTL_SEC); if (reply) freeReplyObject(reply);
            if (rop_hash_get(r, key, "chunk_count", cbuf) == 0) saved_chunk_count = atoi(cbuf);
            if (saved_chunk_count > 0) chunk_count = saved_chunk_count;
            cJSON *resp = cJSON_CreateObject();
            cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
            cJSON_AddNumberToObject(resp, "chunkCount", chunk_count);
            cJSON_AddStringToObject(resp, "uploaded", uploaded);
            cJSON_AddStringToObject(resp, "uploadedChunks", uploaded);
            write_json(resp); cJSON_Delete(resp); rop_disconnect(r); cJSON_Delete(root); return;
        }
    }

    snprintf(sbuf, sizeof(sbuf), "%ld", size);
    snprintf(cbuf, sizeof(cbuf), "%d", chunk_count);
    rop_hash_set(r, key, "user", user);
    rop_hash_set(r, key, "filename", filename);
    rop_hash_set(r, key, "filesize", sbuf);
    rop_hash_set(r, key, "chunk_count", cbuf);
    rop_hash_set(r, key, "uploaded", "");
    redisReply *reply = redisCommand(r, "EXPIRE %s %d", key, CHUNK_SESSION_TTL_SEC); if (reply) freeReplyObject(reply);

    snprintf(dir, sizeof(dir), "%s/%s", CHUNK_TEMP_DIR, md5); mkdir(dir, 0755);

    cJSON *resp = cJSON_CreateObject();
    cJSON_AddNumberToObject(resp, "code", HTTP_RESP_OK);
    cJSON_AddNumberToObject(resp, "chunkCount", chunk_count);
    cJSON_AddStringToObject(resp, "uploaded", "");
    cJSON_AddStringToObject(resp, "uploadedChunks", "");
    write_json(resp); cJSON_Delete(resp);

    rop_disconnect(r); cJSON_Delete(root);
}
static int merge_chunks_local(const char *md5, int chunk_count, const char *outfile)
{
    int out_fd = -1;
    char path[512] = {0};
    char buf[8192];
    out_fd = open(outfile, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (out_fd < 0) return -1;

    for (int i = 0; i < chunk_count; ++i)
    {
        int in_fd = 0;
        ssize_t n = 0;
        snprintf(path, sizeof(path), "%s/%s/%d", CHUNK_TEMP_DIR, md5, i);
        in_fd = open(path, O_RDONLY);
        if (in_fd < 0) { close(out_fd); return -1; }
        while ((n = read(in_fd, buf, sizeof(buf))) > 0)
            if (write(out_fd, buf, (size_t)n) != n) { close(in_fd); close(out_fd); return -1; }
        close(in_fd);
        unlink(path);
    }
    close(out_fd);
    return 0;
}

static void handle_chunk_upload(
    const unsigned char *body, size_t body_len, const char *md5, const char *idx_str,
    const char *upload_user, const char *upload_token)
{
    int idx = 0;
    int lock_rc = 0;
    redisContext *r = NULL;
    char key[512] = {0}, cbuf[32] = {0}, owner[USER_NAME_LEN] = {0};
    int chunk_count = 0;
    char dir[512] = {0}, path[512] = {0};
    int fd = -1;
    size_t written = 0;
    char uploaded[2048] = {0}, nup[2048] = {0};

    if (!upload_user || !upload_token || upload_user[0] == '\0' || upload_token[0] == '\0')
    { write_code(HTTP_RESP_TOKEN_ERR, "token required"); return; }
    if (verify_token((char *)upload_user, (char *)upload_token) != 0)
    { write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }
    if (!is_valid_md5(md5) || !idx_str || idx_str[0] == '\0') { write_code(HTTP_RESP_FAIL, "invalid md5/index"); return; }
    idx = atoi(idx_str);
    if (idx < 0 || idx > 1000000) { write_code(HTTP_RESP_FAIL, "invalid index"); return; }

    r = rop_connectdb_nopwd(redis_ip, redis_port);
    if (!r) { write_code(HTTP_RESP_FAIL, "redis connect fail"); return; }
    lock_rc = ensure_upload_lock(r, md5, upload_user);
    if (lock_rc == 0) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, UPLOAD_BUSY_MSG); return; }
    if (lock_rc < 0) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "redis lock fail"); return; }
    snprintf(key, sizeof(key), "chunk:%s", md5);
    if (rop_is_key_exist(r, key) != 1 || rop_hash_get(r, key, "chunk_count", cbuf) != 0 || rop_hash_get(r, key, "user", owner) != 0)
    { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "chunk session missing"); return; }
    if (strcmp(owner, upload_user) != 0) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, UPLOAD_BUSY_MSG); return; }
    chunk_count = atoi(cbuf);
    if (idx >= chunk_count) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "index out of range"); return; }

    snprintf(dir, sizeof(dir), "%s/%s", CHUNK_TEMP_DIR, md5); mkdir(CHUNK_TEMP_DIR, 0755); mkdir(dir, 0755);
    if (sql_snprintf_safe(path, sizeof(path), "%s/%d", dir, idx) != 0)
    { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "chunk path too long"); return; }
    fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "open chunk fail"); return; }
    while (written < body_len)
    {
        ssize_t n = write(fd, body + written, body_len - written);
        if (n <= 0) break;
        written += (size_t)n;
    }
    close(fd);
    if (written != body_len) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "write chunk fail"); return; }

    rop_hash_get(r, key, "uploaded", uploaded);
    if (!uploaded_contains(uploaded, idx))
    {
        if (uploaded[0] == '\0')
        {
            int n = snprintf(nup, sizeof(nup), "%d", idx);
            if (n < 0 || n >= (int)sizeof(nup))
            { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "uploaded state too long"); return; }
        }
        else
        {
            size_t used = strnlen(uploaded, sizeof(uploaded));
            int n = 0;
            if (used >= sizeof(nup) - 1) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "uploaded state too long"); return; }
            memcpy(nup, uploaded, used);
            nup[used] = '\0';
            n = snprintf(nup + used, sizeof(nup) - used, ",%d", idx);
            if (n < 0 || (size_t)n >= sizeof(nup) - used) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "uploaded state too long"); return; }
        }
        rop_hash_set(r, key, "uploaded", nup);
    }
    redisReply *reply = redisCommand(r, "EXPIRE %s %d", key, CHUNK_SESSION_TTL_SEC); if (reply) freeReplyObject(reply);

    rop_disconnect(r);
    write_code(HTTP_RESP_OK, "ok");
}

static void handle_chunk_merge(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, md5[MD5_LEN] = {0}, filename[FILE_NAME_LEN] = {0};
    int lock_rc = 0;
    redisContext *r = NULL;
    char key[512] = {0}, owner[USER_NAME_LEN] = {0}, sbuf[64] = {0}, cbuf[32] = {0};
    long fsize = 0;
    int chunk_count = 0;
    char merged_file[512] = {0};
    char fileid[TEMP_BUF_MAX_LEN] = {0};
    char dir[512] = {0};

    if (!root || parse_user_token(root, user, token) != 0 || get_js(root, "md5", md5, sizeof(md5)) != 0 || get_js(root, "filename", filename, sizeof(filename)) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    if (!is_valid_md5(md5) || !is_safe_filename(filename)) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid md5/filename"); return; }
    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    r = rop_connectdb_nopwd(redis_ip, redis_port);
    if (!r) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "redis connect fail"); return; }
    lock_rc = ensure_upload_lock(r, md5, user);
    if (lock_rc == 0) { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, UPLOAD_BUSY_MSG); return; }
    if (lock_rc < 0) { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "redis lock fail"); return; }
    snprintf(key, sizeof(key), "chunk:%s", md5);
    if (rop_hash_get(r, key, "user", owner) != 0 || rop_hash_get(r, key, "filesize", sbuf) != 0 || rop_hash_get(r, key, "chunk_count", cbuf) != 0 || strcmp(owner, user) != 0)
    { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "chunk session invalid"); return; }

    fsize = strtol(sbuf, NULL, 10);
    chunk_count = atoi(cbuf);
    if (fsize < 0 || chunk_count <= 0 || chunk_count > 10000) { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "chunk meta invalid"); return; }

    snprintf(merged_file, sizeof(merged_file), "%s/%s.merge", CHUNK_TEMP_DIR, md5);
    if (merge_chunks_local(md5, chunk_count, merged_file) != 0)
    { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "merge local fail"); return; }

    if (fdfs_upload_file_lb(merged_file, fdfs_cli_conf, fileid) != 0)
    { unlink(merged_file); rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "storage upload fail"); return; }
    unlink(merged_file);

    if (save_uploaded_fileinfo(user, filename, md5, fsize, fileid) != 0)
    { rop_disconnect(r); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db save fail"); return; }

    rop_del_key(r, key);
    release_upload_lock(r, md5, user);
    rop_disconnect(r);
    snprintf(dir, sizeof(dir), "%s/%s", CHUNK_TEMP_DIR, md5); rmdir(dir);

    cJSON_Delete(root);
    write_code(HTTP_RESP_OK, "ok");
}

static void sanitize_filename(const char *in, char *out, int out_len)
{
    int j = 0;
    for (int i = 0; in[i] != '\0' && j < out_len - 1; ++i)
    {
        char c = in[i];
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '\"' || c == '<' || c == '>' || c == '|')
            out[j++] = '_';
        else
            out[j++] = c;
    }
    out[j] = '\0';
}

static void sanitize_path_component(const char *in, char *out, int out_len)
{
    int j = 0;
    for (int i = 0; in[i] != '\0' && j < out_len - 1; ++i)
    {
        unsigned char c = (unsigned char)in[i];
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.'))
            out[j++] = '_';
        else
            out[j++] = (char)c;
    }
    out[j] = '\0';
}

static const char *content_type_by_name(const char *filename)
{
    const char *dot = strrchr(filename, '.');
    if (!dot) return "application/octet-stream";
    if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0) return "image/jpeg";
    if (strcasecmp(dot, ".png") == 0) return "image/png";
    if (strcasecmp(dot, ".gif") == 0) return "image/gif";
    if (strcasecmp(dot, ".webp") == 0) return "image/webp";
    if (strcasecmp(dot, ".pdf") == 0) return "application/pdf";
    if (strcasecmp(dot, ".txt") == 0) return "text/plain";
    return "application/octet-stream";
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(const char *src, char *dst, size_t dst_size)
{
    size_t si = 0, di = 0;
    if (!src || !dst || dst_size == 0) return;
    while (src[si] != '\0' && di + 1 < dst_size)
    {
        if (src[si] == '%' && src[si + 1] != '\0' && src[si + 2] != '\0')
        {
            int hi = hex_val(src[si + 1]);
            int lo = hex_val(src[si + 2]);
            if (hi >= 0 && lo >= 0)
            {
                dst[di++] = (char)((hi << 4) | lo);
                si += 3;
                continue;
            }
        }
        if (src[si] == '+')
            dst[di++] = ' ';
        else
            dst[di++] = src[si];
        si++;
    }
    dst[di] = '\0';
}

static void handle_upload(const unsigned char *body, size_t body_len,
                          const char *md5, const char *filename_q,
                          const char *upload_user, const char *upload_token)
{
    char filename[FILE_NAME_LEN] = {0};
    char fileid[TEMP_BUF_MAX_LEN] = {0};
    char safe_user[USER_NAME_LEN] = {0};
    char safe_name[FILE_NAME_LEN] = {0};
    char tmp_file[512] = {0};
    int fd = -1;
    int lock_rc = 0;
    size_t written = 0;
    long fsize = (long)body_len;
    redisContext *r = NULL;

    if (!upload_user || !upload_token || upload_user[0] == '\0' || upload_token[0] == '\0')
    { write_code(HTTP_RESP_TOKEN_ERR, "token required"); return; }
    if (verify_token((char *)upload_user, (char *)upload_token) != 0)
    { write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }
    if (!md5 || !is_valid_md5(md5))
    { write_code(HTTP_RESP_FAIL, "invalid md5"); return; }
    if (!filename_q || filename_q[0] == '\0')
    { write_code(HTTP_RESP_FAIL, "missing filename"); return; }

    url_decode(filename_q, filename, sizeof(filename));
    if (!is_safe_filename(filename))
    { write_code(HTTP_RESP_FAIL, "invalid filename"); return; }

    r = rop_connectdb_nopwd(redis_ip, redis_port);
    if (!r) { write_code(HTTP_RESP_FAIL, "redis connect fail"); return; }
    lock_rc = ensure_upload_lock(r, md5, upload_user);
    if (lock_rc == 0) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, UPLOAD_BUSY_MSG); return; }
    if (lock_rc < 0) { rop_disconnect(r); write_code(HTTP_RESP_FAIL, "redis lock fail"); return; }

    mkdir(CHUNK_TEMP_DIR, 0755);
    sanitize_path_component(upload_user, safe_user, sizeof(safe_user));
    sanitize_path_component(filename, safe_name, sizeof(safe_name));
    snprintf(tmp_file, sizeof(tmp_file), "%s/up_%s_%ld_%s", CHUNK_TEMP_DIR, safe_user, (long)time(NULL), safe_name);

    fd = open(tmp_file, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) { release_upload_lock(r, md5, upload_user); rop_disconnect(r); write_code(HTTP_RESP_FAIL, "open temp fail"); return; }
    while (written < body_len)
    {
        ssize_t n = write(fd, body + written, body_len - written);
        if (n <= 0) break;
        written += (size_t)n;
    }
    close(fd);
    if (written != body_len)
    {
        unlink(tmp_file);
        release_upload_lock(r, md5, upload_user);
        rop_disconnect(r);
        write_code(HTTP_RESP_FAIL, "write temp fail");
        return;
    }

    if (fdfs_upload_file_lb(tmp_file, fdfs_cli_conf, fileid) != 0)
    {
        unlink(tmp_file);
        release_upload_lock(r, md5, upload_user);
        rop_disconnect(r);
        write_code(HTTP_RESP_FAIL, "storage upload fail");
        return;
    }
    unlink(tmp_file);

    if (save_uploaded_fileinfo(upload_user, filename, md5, fsize, fileid) != 0)
    {
        release_upload_lock(r, md5, upload_user);
        rop_disconnect(r);
        write_code(HTTP_RESP_FAIL, "db save fail");
        return;
    }

    release_upload_lock(r, md5, upload_user);
    rop_disconnect(r);
    write_code(HTTP_RESP_OK, "ok");
}

static void handle_download(const unsigned char *body)
{
    cJSON *root = cJSON_Parse((const char *)body);
    char user[USER_NAME_LEN] = {0}, token[TOKEN_LEN] = {0}, md5[MD5_LEN] = {0}, filename[FILE_NAME_LEN] = {0}, owner[USER_NAME_LEN] = {0};
    MYSQL *conn = NULL;
    char eu[USER_NAME_LEN * 2 + 1] = {0}, em[MD5_LEN * 2 + 1] = {0}, en[FILE_NAME_LEN * 2 + 1] = {0}, eo[USER_NAME_LEN * 2 + 1] = {0};
    char sql[1024] = {0};
    char file_id[512] = {0};
    int accessible = 0;
    FILE *fp = NULL;
    char safe_name[FILE_NAME_LEN] = {0};
    char safe_user[USER_NAME_LEN] = {0};
    char local_file[512] = {0};
    struct stat st;
    char share_id_for_rank[65] = {0};

    if (!root || parse_file_action(root, user, token, md5, filename) != 0)
    { if (root) cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "invalid params"); return; }
    cJSON *on = cJSON_GetObjectItem(root, "owner");
    if (!on) on = cJSON_GetObjectItem(root, "file_owner");
    if (on && on->valuestring) snprintf(owner, sizeof(owner), "%s", on->valuestring);

    if (verify_token(user, token) != 0) { cJSON_Delete(root); write_code(HTTP_RESP_TOKEN_ERR, "token invalid"); return; }

    conn = msql_conn(mysql_user, mysql_pwd, mysql_db);
    if (!conn) { cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "db connect fail"); return; }
    mysql_query(conn, "set names utf8mb4");

    esc(conn, user, eu, sizeof(eu)); esc(conn, md5, em, sizeof(em)); esc(conn, filename, en, sizeof(en));
    if (owner[0]) esc(conn, owner, eo, sizeof(eo));

    if (sql_snprintf_safe(sql, sizeof(sql), "select f.file_id from file_info f join user_file_list u on f.md5=u.md5 where u.user='%s' and u.md5='%s' and u.file_name='%s' limit 1", eu, em, en) != 0)
    { msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return; }
    if (mysql_query(conn, sql) == 0)
    {
        MYSQL_RES *res = mysql_store_result(conn);
        if (res)
        {
            MYSQL_ROW row = mysql_fetch_row(res);
            if (row && row[0]) { snprintf(file_id, sizeof(file_id), "%s", row[0]); accessible = 1; snprintf(owner, sizeof(owner), "%s", user); }
            mysql_free_result(res);
        }
    }

    if (!accessible)
    {
        if (owner[0])
        {
            if (sql_snprintf_safe(sql, sizeof(sql), "select f.file_id,s.owner,s.share_id from file_info f join share_record s on f.md5=s.md5 where s.owner='%s' and s.md5='%s' and s.file_name='%s' and s.scope='public' and s.status=1 limit 1", eo, em, en) != 0)
            { msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return; }
        }
        else
        {
            if (sql_snprintf_safe(sql, sizeof(sql), "select f.file_id,s.owner,s.share_id from file_info f join share_record s on f.md5=s.md5 where s.md5='%s' and s.file_name='%s' and s.scope='public' and s.status=1 limit 1", em, en) != 0)
            { msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "sql too long"); return; }
        }
        if (mysql_query(conn, sql) == 0)
        {
            MYSQL_RES *res = mysql_store_result(conn);
            if (res)
            {
                MYSQL_ROW row = mysql_fetch_row(res);
                if (row && row[0])
                {
                    snprintf(file_id, sizeof(file_id), "%s", row[0]);
                    accessible = 1;
                    if (row[1]) snprintf(owner, sizeof(owner), "%s", row[1]);
                    if (row[2]) snprintf(share_id_for_rank, sizeof(share_id_for_rank), "%s", row[2]);
                }
                mysql_free_result(res);
            }
        }
    }

    if (!accessible || !is_safe_fileid(file_id))
    { msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "no access"); return; }

    sanitize_filename(filename, safe_name, sizeof(safe_name));
    sanitize_path_component(user, safe_user, sizeof(safe_user));
    snprintf(local_file, sizeof(local_file), "/tmp/dl_%s_%s", safe_user, safe_name);
    if (fdfs_download_file(file_id, fdfs_cli_conf, local_file) != 0)
    { msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "download fail"); return; }

    if (stat(local_file, &st) != 0)
    { unlink(local_file); msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "download fail"); return; }

    fp = fopen(local_file, "rb");
    if (!fp)
    { unlink(local_file); msql_close(conn); cJSON_Delete(root); write_code(HTTP_RESP_FAIL, "download fail"); return; }

    printf("Content-Type: %s\r\n", content_type_by_name(filename));
    printf("Content-Length: %ld\r\n", (long)st.st_size);
    printf("Content-Disposition: attachment; filename=\"%s\"\r\n", safe_name);
    printf("\r\n");
    char buf[8192];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) fwrite(buf, 1, n, stdout);
    fclose(fp);
    unlink(local_file);

    if (owner[0])
    {
        esc(conn, owner, eo, sizeof(eo));
        if (share_id_for_rank[0] == '\0')
        {
            if (sql_snprintf_safe(sql, sizeof(sql), "select share_id from share_record where owner='%s' and md5='%s' and file_name='%s' and scope='public' and status=1 limit 1", eo, em, en) != 0)
            { msql_close(conn); cJSON_Delete(root); return; }
            process_result_one(conn, sql, share_id_for_rank);
        }
        if (sql_snprintf_safe(sql, sizeof(sql), "update user_file_list set pv=pv+1 where user='%s' and md5='%s' and file_name='%s'", eo, em, en) != 0)
        { msql_close(conn); cJSON_Delete(root); return; }
        mysql_query(conn, sql);
        if (sql_snprintf_safe(sql, sizeof(sql), "update share_record set pv=pv+1 where owner='%s' and md5='%s' and file_name='%s' and scope='public' and status=1", eo, em, en) != 0)
        { msql_close(conn); cJSON_Delete(root); return; }
        mysql_query(conn, sql);
        if (share_id_for_rank[0] != '\0') rank_redis_zincr_public(share_id_for_rank);
    }

    msql_close(conn);
    cJSON_Delete(root);
}

int main(void)
{
    read_cfg();
    mkdir(CHUNK_TEMP_DIR, 0755);

    while (FCGI_Accept() >= 0)
    {
        char cmd[64] = {0}, order[32] = {0}, q_md5[MD5_LEN] = {0}, q_idx[32] = {0}, q_filename[FILE_NAME_LEN * 4] = {0};
        char q_user[USER_NAME_LEN] = {0}, q_token[TOKEN_LEN] = {0};
        const char *h_user = getenv("HTTP_X_USER");
        const char *h_token = getenv("HTTP_TOKEN");
        const char *upload_user = NULL;
        const char *upload_token = NULL;
        char *query = getenv("QUERY_STRING");
        unsigned char *body = NULL;
        size_t body_len = 0;
        size_t max_body = FILE_JSON_MAX_BODY;

        cleanup_stale_chunk_temp();

        if (query)
        {
            query_parse_key_value(query, "cmd", cmd, NULL);
            query_parse_key_value(query, "order", order, NULL);
            query_parse_key_value(query, "md5", q_md5, NULL);
            query_parse_key_value(query, "index", q_idx, NULL);
            query_parse_key_value(query, "filename", q_filename, NULL);
            query_parse_key_value(query, "user", q_user, NULL);
            query_parse_key_value(query, "token", q_token, NULL);
        }
        upload_user = q_user[0] ? q_user : h_user;
        upload_token = q_token[0] ? q_token : h_token;

        if (strcmp(cmd, "chunk_upload") == 0 || strcmp(cmd, "upload") == 0) max_body = FILE_CHUNK_MAX_BODY;
        if (read_body(&body, &body_len, max_body) != 0) { write_code(HTTP_RESP_FAIL, "bad request"); continue; }

        if (strcmp(cmd, "list") == 0) handle_list(body, order[0] ? order : "normal");
        else if (strcmp(cmd, "delete") == 0) handle_delete(body);
        else if (strcmp(cmd, "md5_check") == 0) handle_md5_check(body);
        else if (strcmp(cmd, "chunk_init") == 0) handle_chunk_init(body);
        else if (strcmp(cmd, "chunk_upload") == 0) handle_chunk_upload(body, body_len, q_md5, q_idx, upload_user, upload_token);
        else if (strcmp(cmd, "chunk_merge") == 0) handle_chunk_merge(body);
        else if (strcmp(cmd, "upload") == 0) handle_upload(body, body_len, q_md5, q_filename, upload_user, upload_token);
        else if (strcmp(cmd, "download") == 0) handle_download(body);
        else write_code(HTTP_RESP_FAIL, "unsupported cmd");

        free(body);
    }

    return 0;
}
