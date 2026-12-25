# 双节点部署说明（M4 配置，未在本机验证）

本目录提供同一 Go 镜像的双节点部署、MySQL 8、Redis 7、单 broker KRaft Kafka 与 Nginx 样例。MinIO 按规格使用用户自建服务，不在 Compose 中替换或创建 Bucket。

## 准备

不要提交真实凭据。先准备被 `.gitignore` 忽略的本地目录：

```powershell
New-Item -ItemType Directory -Force deploy/runtime/node-01, deploy/runtime/node-02
Copy-Item deploy/config.yaml.example deploy/runtime/node-01/config.yaml
Copy-Item deploy/config.yaml.example deploy/runtime/node-02/config.yaml
$env:GOIM_MYSQL_ROOT_PASSWORD = "<本地 Compose 数据库密码>"
```

分别编辑两个 `config.yaml`：填写相同 MySQL root 密码、项目所有者自建 MinIO 的地址和密钥、随机 JWT 密钥。两份配置的 `node_id` 可保持 `node-01`，容器启动参数会分别覆盖为 `node-01`/`node-02`。

## 启动

```powershell
docker compose -f deploy/compose.yaml up --build -d
docker compose -f deploy/compose.yaml ps
```

入口为 `http://127.0.0.1:8080`，Nginx 使用 `least_conn` 分配新 HTTP/WS 连接；已建立 WebSocket 保持在原节点。`/ws` 已配置 Upgrade、HTTP/1.1 与 120 秒读写超时。

该 Compose 是开发/验收拓扑：MySQL、Redis、Kafka、Nginx 都是单点，Kafka 单 broker replication factor 1 不代表生产高可用。正式环境应使用项目所有者已有的高可用基础设施并启用 TLS/WSS。

## 验证边界

当前机器 Docker daemon 不可用、Redis Windows 可执行文件因系统 DLL 重定位无法启动、Qt 6 不在本机，因此此 Compose 文件只完成静态编写与语法审阅，**尚未在本机执行 `docker compose up`，不得标记为已部署验收**。已通过自动化验证的 MySQL Outbox 租约、嵌入式 Redis 兼容路由/PubSub 与 Kafka 单 broker 联调结果记录在 `docs/PROGRESS.md`。
