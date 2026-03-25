#!/bin/bash
set -e

run_db_migration() {
  if [ ! -f /app/conf/migrate.sql ]; then
    echo "[migrate] skip: /app/conf/migrate.sql not found"
    return 0
  fi

  if ! command -v mysql >/dev/null 2>&1; then
    echo "[migrate] skip: mysql client not found"
    return 0
  fi

  mapfile -t cfg < <(python3 - <<'PY'
import json
cfg = json.load(open('/app/conf/cfg.json', 'r', encoding='utf-8'))
m = cfg.get('mysql', {})
print(m.get('ip', '127.0.0.1'))
print(m.get('port', '3306'))
print(m.get('user', 'root'))
print(m.get('password', ''))
print(m.get('database', ''))
PY
)

  if [ "${#cfg[@]}" -lt 5 ]; then
    echo "[migrate] skip: invalid mysql config"
    return 0
  fi

  local mysql_host="${cfg[0]}"
  local mysql_port="${cfg[1]}"
  local mysql_user="${cfg[2]}"
  local mysql_pwd="${cfg[3]}"
  local mysql_db="${cfg[4]}"

  if [ -z "$mysql_db" ]; then
    echo "[migrate] skip: mysql database empty"
    return 0
  fi

  echo "[migrate] applying schema migration on ${mysql_host}:${mysql_port}/${mysql_db}"
  if MYSQL_PWD="$mysql_pwd" mysql \
      --host="$mysql_host" \
      --port="$mysql_port" \
      --user="$mysql_user" \
      "$mysql_db" < /app/conf/migrate.sql; then
    echo "[migrate] migration finished"
  else
    echo "[migrate] warning: migration failed, continue startup"
  fi
}

redis-server --daemonize yes
sleep 1

mkdir -p /tmp/chunks
mkdir -p /fastdfs_data_and_log/client
mkdir -p /data/faiss

run_db_migration

echo "start auth"
spawn-fcgi -a 0.0.0.0 -p 10000 -f /app/bin_cgi/auth

echo "start file"
spawn-fcgi -a 0.0.0.0 -p 10001 -f /app/bin_cgi/file

echo "start share"
spawn-fcgi -a 0.0.0.0 -p 10002 -f /app/bin_cgi/share

echo "start ai"
spawn-fcgi -a 0.0.0.0 -p 10012 -f /app/bin_cgi/ai

echo "all new cgi started"

exec tail -f /dev/null
