# GoIM — Go 分布式即时通信系统

可运行、可测试、可部署的 Go 分布式 IM 服务端（模块化单体，多实例部署）与 Qt 6/C++17 桌面客户端。

- 开发约定见 [AGENTS.md](AGENTS.md)，详细规格见 [DEVELOPMENT_SPEC.md](DEVELOPMENT_SPEC.md)，阶段进度与实测记录见 [docs/PROGRESS.md](docs/PROGRESS.md)。
- 技术栈固定：Go（Cobra、Viper、Gin、Gorilla WebSocket、GORM/MySQL、go-redis、kafka-go、MinIO Go SDK、Zap、JWT）、Qt 6 Widgets/Network/WebSockets/SQL、Nginx、Docker Compose、自建 MinIO。

## 目录结构

```
cmd/                       Cobra 入口（仅 root 与 server）
internal/
  api/{handler,response,middleware,router,dto,mapper}
  app/                     依赖装配、启动与优雅停止
  service/                 业务规则与事务
  repository/              数据访问
  im/                      连接、心跳与路由（M3/M4）
  worker/                  Outbox / Kafka 异步任务（M4）
  infrastructure/          MySQL / Redis / Kafka / MinIO 客户端（M1/M4/M7）
pkg/{config,logger,errcode,jwt,utils}
sql/init.sql               数据库初始化脚本（不使用 AutoMigrate）
configs/                   Nginx 与部署配置模板（M4）
deploy/                    Docker Compose / Dockerfile（M4）
client/                    Qt 6/C++17 桌面客户端（M2 起）
docs/                      进度、协议与部署说明
```

## 配置

服务端只加载仓库根目录的 `config.yaml`（Viper 反序列化为强类型配置），不使用环境变量配置体系，也没有 `config.dev.yaml` / `config.prod.yaml`。`config.yaml` 已被 `.gitignore` 忽略，**不要提交真实密钥**。

将下面模板复制为 `config.yaml` 并按本地环境填写：

```yaml
server:
  port: 8080
  mode: debug            # debug / release / test，仅用于设置 Gin 模式
  node_id: node-01       # 逻辑节点标识；多实例部署时每个实例配置不同值
mysql:
  host: 127.0.0.1
  port: 3306
  username: root
  password: "<填写本地密码>"
  database: distributed_im
redis:
  addr: 127.0.0.1:6379
  password: ""
  db: 0
kafka:
  brokers: ["127.0.0.1:9092"]
  topic: im.message.created
  group_id: im-dispatch-v1
minio:
  endpoint: "127.0.0.1:9000"
  access_key: "<自建 MinIO Access Key>"
  secret_key: "<自建 MinIO Secret Key>"
  bucket: im-files
  use_ssl: false
jwt:
  secret: "<至少 16 位的安全随机密钥>"
  expire: 24h
logger:
  level: debug           # debug / info / warn / error
  format: console        # console / json
```

## 构建与运行

要求 Go 1.26+（见 `go.mod`）。

```powershell
go mod tidy
go build -o bin/goim.exe .
.\bin\goim.exe server
```

常用命令：

```powershell
go run . server                                # 使用根目录 config.yaml 启动 node-01
go run . server --node-id node-02 --port 8082  # 覆盖节点标识与端口，启动第二实例
go test ./...                                  # 单元测试
go vet ./...
```

健康检查：

- `GET /healthz`：进程存活探针，仅说明 HTTP 服务可以响应。
- `GET /readyz`：节点是否可接收新连接；除进程状态外还对 MySQL 与 Redis 做 2s 超时 `Ping`，启动中、依赖不可用或排空时返回 HTTP 503（业务码 10004）。

所有 `/api/v1` 接口返回统一泛型结构 `Result<T>`：`{"code":0,"message":"ok","data":{...},"request_id":"..."}`；网络 JSON 中所有数据库 ID 与会话 seq 均为十进制字符串。

## 已实现接口（M1）

| 方法 | 路径 | 认证 | 说明 |
| --- | --- | --- | --- |
| POST | `/api/v1/auth/register` | 否 | 用户名（3–32 位，小写归一化）、密码（8–72 字节）、可选昵称；201 返回用户 DTO；限流 10 次/分/IP |
| POST | `/api/v1/auth/login` | 否 | 用户名 + 密码 + 可选 `device_id`；返回 `user`、`access_token`、`refresh_token`、`expires_at`；限流 30 次/分/IP |
| POST | `/api/v1/auth/refresh` | 否 | 用 `refresh_token` 轮换得到新 access/refresh；旧 refresh 立即失效；限流 60 次/分/IP |
| POST | `/api/v1/auth/logout` | 是 | 吊销当前会话（`sid`），返回 `data: null` |
| GET | `/api/v1/users/me` | 是 | 当前用户资料 |
| GET | `/api/v1/users/search?q=&page=&page_size=` | 是 | 按用户名/昵称模糊搜索（`q` 必填，最长 64 字符；`page_size` 最大 100）；限流 60 次/分/用户 |

常用业务码：`0` 成功、`10001` 参数错误（400）、`10003` 触发限流（429）、`10004` 未就绪（503）、`11001` 未认证（401）、`11004` 令牌无效/过期（401）、`11005` 会话已吊销（401）、`12002` 用户名或密码错误（401）、`12003` 用户名已存在（409）。业务码与 HTTP 状态码一一对应。

## 集成测试

仓储与 Redis 集成测试默认跳过（`t.Skipf`），仅在设置环境变量后针对隔离的测试库执行，不会触碰真实服务：

```powershell
$env:GOIM_TEST_MYSQL_DSN = "root:<本地隔离密码>@tcp(127.0.0.1:13306)/distributed_im_test?charset=utf8mb4&parseTime=true&loc=UTC&multiStatements=true"
$env:GOIM_TEST_REDIS_ADDR = "127.0.0.1:16379"
go test -count=1 ./internal/repository/ ./internal/infrastructure/redis/
```

数据库需事先创建并以 `sql/init.sql` 初始化；DSN 数据库名必须以 `_test` 结尾（测试会拒绝其他库名）。

## 阶段状态

| 里程碑 | 内容 | 状态 |
| --- | --- | --- |
| M0 | 工程骨架、配置、日志、错误与响应、健康检查、文档 | 已完成（见 docs/PROGRESS.md） |
| M1 | 数据库初始化、认证与会话 | 已完成（见 docs/PROGRESS.md） |
| M2–M8 | 好友/会话、WebSocket 消息、多节点路由/Kafka、同步回执、群组、MinIO 附件、验收 | 计划中 |

客户端、部署与接口说明将在对应里程碑补充到 `docs/` 与 `client/README.md`。
