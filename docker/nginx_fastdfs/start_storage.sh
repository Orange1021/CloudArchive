#!/bin/bash
set -e

echo "start storage node..."
/usr/bin/fdfs_storaged /etc/fdfs/storage.conf start
sleep 3
lsof -i:23000 || echo "storage not listening on 23000"

exec tail -f /dev/null
