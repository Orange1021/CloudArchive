# CloudArchive (云存储系统)

CloudArchive is a file storage platform built with `Nginx + FastCGI (C/C++) + FastDFS + MySQL + Redis + React`.
It provides a single HTTPS API surface and a web client for file management, sharing, and AI search.

## Current Features

- User register, login, logout, token validation
- File list, chunk upload, merge, download, delete
- Public share, link share, resolve, save-to-my-files
- Public feed and download ranking
- AI describe, semantic search, rebuild index, API key management

## Tech Stack

- Frontend: React 18, Ant Design 5
- Backend: C/C++ FastCGI (`spawn-fcgi`)
- Gateway: Nginx (HTTPS + API reverse proxy)
- Storage: FastDFS
- Data: MySQL 8, Redis
- Vector search: FAISS
- Deployment: Docker Compose

## Services and Ports

`docker/docker-compose.yaml` starts 5 services:

1. `tc_fcgi_nginx_fastdfs`
- Ports: `80`, `443`
- Responsibility: web UI, HTTPS, API proxy, FastDFS file access

2. `tc_fcgi_storage_g2`
- Responsibility: FastDFS storage node (`group2`)

3. `tc_fcgi_storage_g3`
- Responsibility: FastDFS storage node (`group3`)

4. `tc_fcgi_app`
- Ports: `10000-10013`
- Responsibility: FastCGI business services
  - `10000`: auth
  - `10001`: file
  - `10002`: share
  - `10012`: ai

5. `tc_fcgi_mysql`
- Port mapping: `3307 -> 3306`
- Responsibility: MySQL

## Project Structure

```text
.
|- common/                  # shared C/C++ modules
|- conf/                    # configuration files
|- include/                 # headers
|- src_cgi/                 # FastCGI source code
|- frontend/                # React web client
|- docker/
|  |- docker-compose.yaml
|  |- fastcgi_app/
|  |- nginx_fastdfs/
|  `- mysql/
|- deps/                    # offline dependency archives
`- Makefile
```

## Quick Start

From project root:

```bash
docker compose -f docker/docker-compose.yaml up -d --build
```

Check status:

```bash
docker compose -f docker/docker-compose.yaml ps
```

Check logs:

```bash
docker compose -f docker/docker-compose.yaml logs -f
```

Access:

- Web: `https://localhost/`
- API: `https://localhost/api/*`

## API Routes

Nginx exposes four backend routes:

- `POST /api/auth`
- `POST /api/file`
- `POST /api/share`
- `POST /api/ai`

Specific actions are selected by `cmd` query parameter.

### Auth (`/api/auth`)

- `cmd=register`
- `cmd=login`
- `cmd=whoami`
- `cmd=logout`

### File (`/api/file`)

- `cmd=list`
- `cmd=md5_check`
- `cmd=upload` (small file direct upload)
- `cmd=chunk_init`
- `cmd=chunk_upload`
- `cmd=chunk_merge`
- `cmd=download`
- `cmd=delete`

### Share (`/api/share`)

- `cmd=create`
- `cmd=cancel`
- `cmd=list_public`
- `cmd=ranking`
- `cmd=resolve`
- `cmd=save`

### AI (`/api/ai`)

- `cmd=describe`
- `cmd=search`
- `cmd=rebuild`
- `cmd=get_apikey`
- `cmd=set_apikey`

## Data Initialization

- MySQL first boot runs: `docker/mysql/init.sql`
- `fastcgi_app` startup runs: `/app/conf/migrate.sql`

## Frontend Development

```bash
cd frontend
npm install
npm start
```

Production build:

```bash
cd frontend
npm run build
```

## Backend Build (Container)

```bash
docker compose -f docker/docker-compose.yaml build fastcgi_app
```

## Smoke Check

```bash
curl -k https://localhost/api/share?cmd=list_public
```

If response is `HTTP 200` and valid JSON, gateway and backend routing are healthy.

## LB Smoke Test

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/lb_smoke.ps1 -Count 9
```

The script will print each uploaded file's `file_id` and the final distribution by `group1/group2/group3`.

## Notes

- HTTPS uses a self-signed certificate by default.
- Chunk size is configured in `frontend/src/config/index.js`.
- Frontend API endpoints are configured in `frontend/src/config/index.js`.
