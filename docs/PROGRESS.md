# GoIM 开发进度记录

本文件按里程碑记录完成项、实际执行的命令与结果、剩余事项与限制、构建环境以及提交说明。只记录真实执行过的测试与观察到的结果；未运行或缺少外部环境的验收项明确标注为未验证。

## 构建环境（本机）

| 组件 | 状态 | 位置 / 说明 |
| --- | --- | --- |
| Go | 可用 | `go1.26.7 windows/amd64`，位于 `E:\Compile environment\go`（路径含空格），`GOPROXY=https://goproxy.cn,direct` |
| GCC (cgo) | 可用（需变通） | MSYS2 GCC 15.2.0，位于 `E:\Compile environment\msys64\mingw64\bin`（路径含空格） |
| Git | 可用 | 2.47.1 |
| CMake | 可用 | 4.0.1 |
| Qt 6 | **可用（2026-12-26 更新）** | 已通过 MSYS2 安装 Qt 6.10.0，位于 `E:\Compile environment\msys64\mingw64`；Qt Creator 与 SQLite 驱动可用，CMake 配置、客户端编译与 Qt Test 已通过 |
| Docker | **不可用** | Docker daemon 未运行；Compose 部署验证受阻 |
| MySQL | 二进制可用 | `E:\Compile environment\Mysql\mysql-8.0.43-winx64\bin`；本机 3306 的 root 密码未知，不窥探、不复用；后续集成测试使用独立 datadir + 独立端口（如 13306）隔离实例 |
| Redis | 二进制可用 | `/d/Workspaces/redis`；本机 6379 已被占用，后续集成测试使用独立端口（如 16379） |
| Kafka | 二进制可用 | 3.5.0，位于 `/e/kafka_2.13-3.5.0`；后续集成测试使用独立 broker 端口（如 19092）与独立 data 目录 |
| Nginx / MinIO | 未发现 | 后续里程碑如无法本地运行，将如实记录受阻范围，仅做配置模板与可验证部分 |

### Windows 下 `go test -race` 的 cgo 变通

- 问题：MSYS2 位于含空格的路径下，cgo 无法解析含空格的 `CC` 路径；且 `cc1.exe` 需要 `mingw64/bin` 在 `PATH` 中才能找到 DLL。
- 做法：在 PowerShell 中执行 `subst G: 'E:\Compile environment\msys64'`（临时盘符映射，重启后失效，可用 `subst G: /D` 移除），然后：

```bash
PATH="/g/mingw64/bin:$PATH" CC="G:/mingw64/bin/gcc.exe" go test -race ./...
```

- 另外创建过临时目录联接 `C:\Users\34612\AppData\Local\Temp\goim-msys64` → `E:\Compile environment\msys64`（单独使用未解决问题，保留无影响，可删除）。
- 普通 `go test ./...` 不需要上述变通。

---

## M0 — 工程骨架、配置、日志、错误响应与健康检查

### 完成项

- Git 与 `.gitignore`：忽略 `/config.yaml`、`*.local.yaml`、`.env*`、构建产物（`/goim`、`bin/`、`dist/`、`build/`、`/client/build*/`）、`/runtime/`、日志、SQLite 文件与 IDE 文件；`go.sum` 纳入版本控制。
- Go module `goim`（Go 1.26.7），依赖 Cobra、Viper、Gin、Zap、google/uuid（其余依赖在后续里程碑按需引入）。
- `pkg/config`：强类型 `Config`；`Load` 仅加载仓库根目录 `config.yaml`（Viper）；`Validate` 校验端口、Gin 模式、node_id 格式、MySQL/Redis/Kafka/MinIO 必填项、JWT 密钥长度（≥16）与有效期、日志级别与格式；错误信息不泄露密码/密钥。
- `pkg/logger`：全局 Zap Logger，支持 `debug/info/warn/error` 与 `console/json`，默认注入 `node_id` 字段；未初始化时为 Nop。
- `pkg/errcode`：`AppError{Code, Message, cause}`，提供 `New`、`Wrap`、`Unwrap`、`Is`，兼容标准库 `errors.Is/As`；`Wrap` 返回新对象，不修改全局预定义错误；业务码分段规划为 100xx/110xx/120xx/130xx/140xx/150xx/160xx/170xx。
- `pkg/utils`：请求 ID 校验/生成；运行时实例 ID `<node_id>-<8位十六进制>`（理由见下）。
- `internal/api/response`：泛型 `Result[T]`、`PageResult[T]`、`CursorPage[T]`；业务码到 HTTP 状态码显式映射；未知业务码或空消息统一返回 10002/500；5xx 错误只在此边界记录一次内部原因日志（含 `request_id`）。
- `internal/api/middleware`：`RequestID`（合法传入保留，否则生成，回写响应头与上下文）、`AccessLog`（记录 request_id/method/path/status/latency_ms/client_ip；不记录 body/query/Authorization；`/healthz` `/readyz` 降为 Debug）、`Recovery`（捕获 panic，对外隐藏细节，重新抛出 `http.ErrAbortHandler`）。
- `internal/api/dto`、`internal/api/handler`：健康检查 DTO 与处理器（`/healthz`、`/readyz`）。
- `internal/api/router`：`gin.New()`，不信任代理头（`SetTrustedProxies(nil)`），`HandleMethodNotAllowed`，JSON 404（10005）与 405（10006）。
- `internal/app`：依赖装配、`gin.SetMode(cfg.Server.Mode)`、`http.Server` 超时（ReadHeader 5s / Read 15s / Write 30s / Idle 60s）、就绪标志、监听、收到取消信号后先置不就绪再 10s 内优雅停止。
- `cmd`：仅 `root` 与 `server` 命令；`server` 支持 `--node-id`、`--port` 覆盖配置（覆盖后重新校验）；`main.go`。
- 本地 `config.yaml`（已被 `.gitignore` 忽略，未提交）与 `README.md`（配置模板、构建运行、健康检查说明）。

### 实际执行的命令与结果

| 命令 | 结果 |
| --- | --- |
| `gofmt -l .` | 无输出（全部已格式化） |
| `go vet ./...` | 通过，无输出 |
| `go test ./...` | 全部通过：`internal/api/response`、`internal/api/router`、`pkg/config`、`pkg/errcode`、`pkg/utils` ok；其余包无测试文件 |
| `PATH="/g/mingw64/bin:$PATH" CC="G:/mingw64/bin/gcc.exe" go test -race ./...` | 全部通过（response 3.761s、router 4.601s、config 4.666s、errcode 1.949s、utils 2.784s） |
| `go build -o bin/goim.exe .` | 成功（二进制位于被忽略的 `bin/`） |
| 启动 `./bin/goim.exe server` 后 `curl`（见下） | 通过 |

实际启动验证（读取本地 `config.yaml`，node-01，端口 8080）：

- `GET /healthz` → HTTP 200，`{"code":0,"message":"ok","data":{"status":"ok","node_id":"node-01","instance_id":"node-01-36d0ed16","time":"..."},"request_id":"f35f322c-..."}`，响应头 `X-Request-Id` 与 body `request_id` 一致。
- `GET /readyz` → HTTP 200，`data.status = "ready"`。
- `GET /nope` → HTTP 404，`{"code":10005,"message":"route not found","data":null,...}`。
- `POST /healthz` → HTTP 405，`{"code":10006,"message":"method not allowed","data":null,...}`，带 `Allow: GET`。
- 带 `X-Request-ID: client-req-0001` 的 `GET /healthz` → 响应头与 body 均保留 `client-req-0001`。
- 服务日志可见 `http server listening` 与逐请求访问日志（`/healthz` `/readyz` 为 DEBUG，其余 INFO），未输出任何敏感信息。
- 说明：在 Git Bash 中用 `kill <pid>` 终止进程，进程退出（端口拒绝连接、`tasklist` 无 `goim.exe`），但未在日志中捕获到优雅停止日志；优雅停止路径由代码实现保证，Windows 下以 Ctrl+C 运行时会走 `signal.NotifyContext` 分支，未单独做端到端验证。

### 设计决策

- **运行时实例 ID**：配置的 `server.node_id` 为逻辑节点标识（如 node-01、node-02，健康检查与验收按此区分节点）；每次进程启动再派生 `<node_id>-<8位十六进制>` 作为运行时实例 ID，用于后续 Redis 节点键、路由值与 Pub/Sub 频道，避免同一 node_id 重启或误配重复时冲突。
- **业务码 → HTTP 状态码显式映射**：`response.HTTPStatusForCode` 中逐个登记；未登记业务码按 500 处理且对外返回通用错误 10002。
- **请求 ID 工具放在 `pkg/utils`**：供 middleware、response 与后续 WS/客户端共用，避免 middleware 与 response 之间循环依赖。
- **访问日志**：只记录元数据，不记录请求体、查询串和认证头，避免泄露 token、密码与聊天正文。

### 剩余事项与限制

- 尚无数据库、Redis、Kafka、MinIO 连接（在 M1/M4/M7 接入）；`/readyz` 当前仅表示 HTTP 服务已就绪。
- Qt 6 工具链缺失、Docker daemon 未运行，影响后续 M2 起的客户端构建与 M4 的 Compose 验证，届时继续完成可验证部分并如实记账。
- 无远程仓库，不执行 push。

### 提交

- `a853b22` chore: initialize project and configuration
- `9c23c57` feat: add unified errors and responses
- `aed2299` feat: add application server entrypoint
- 最新一条 `docs: record M0 progress`（本文件所在提交）

## M1 — 持久化基础与账号认证

### 完成项

- **数据库初始化脚本** `sql/init.sql`：建库后由脚本创建 10 张表（`users`、`user_sessions`、`friend_requests`、`friendships`、`conversations`、`direct_pairs`、`conversation_members`、`messages`、`message_outbox`、`attachments`），InnoDB / utf8mb4_0900_ai_ci / `DATETIME(3)`（UTC），全部 `CREATE TABLE IF NOT EXISTS` 可重复执行；不使用 AutoMigrate，不加 migrate 命令。
- **模型与仓储层** `internal/model`、`internal/repository`：User / Session 仓储（注册、按用户名查询、搜索、会话创建、按哈希查找、轮换、吊销），仓储错误统一映射为 `errcode.AppError`，不向调用方泄露驱动错误。
- **基础设施客户端** `internal/infrastructure/mysql`（GORM + 连接池，启动 `Ping` 校验）、`internal/infrastructure/redis`（go-redis/v9，固定窗口限流 Lua 脚本 `Allow`，误配置为 no-op）。
- **认证原语**：`pkg/jwt`（HS256，claims 含十进制字符串 `uid`/`sid` 与 `iat`/`exp`，过期/非法分别返回 `ErrTokenExpired` / `ErrTokenInvalid`）；`pkg/utils`（bcrypt 密码哈希/校验、32 字节随机 refresh token、SHA-256 哈希）。
- **Service 层** `internal/service`：`AuthService`（注册、登录、刷新轮换、登出吊销、按 access token 鉴权并检查会话是否已吊销）、`UserService`（`/users/me` 与搜索校验及分页）。
- **API 层** `internal/api/{dto,mapper,handler,response,middleware,router}`：
  - `POST /api/v1/auth/register`（201，仅返回用户 DTO）、`POST /api/v1/auth/login`、`POST /api/v1/auth/refresh`、`POST /api/v1/auth/logout`（需认证）、`GET /api/v1/users/me`（需认证）、`GET /api/v1/users/search?q=&page=&page_size=`（需认证）。
  - 鉴权中间件 `middleware.Auth`：Bearer JWT → 校验签名/过期 → 查会话 `revoked_at` → 注入 `auth.user_id` / `auth.session_id`；错误分别映射 10001/11001/11004/11005。
  - 限流中间件 `middleware.RateLimit`：注册 10 次/分/IP、登录 30 次/分/IP、刷新 60 次/分/IP（键 `im:rate:auth:{action}:{ip}`）、搜索 60 次/分/用户（键 `im:rate:{uid}:search`）；Redis 出错时放行（fail-open）并记录。
  - Mapper 只构建 DTO，不暴露 `password_hash`、`refresh_hash` 或底层错误；所有 ID 字段为十进制字符串。
- **依赖装配** `internal/app/app.go`：`app.New` 先校验配置并设置 Gin 模式，再依次打开 MySQL 与 Redis（超时 10s，后者失败时关闭前者），装配仓储/服务/Handler/路由；`Ready()` 在 MySQL 与 Redis 均 `Ping`（2s 超时）成功时返回 true；`Close()` 幂等，依次关闭 Redis 与 MySQL 并合并错误；`Run` 优雅停止后关闭依赖。
- **测试**：单元测试覆盖 `AppError`/response 映射、mapper 字段脱敏、JWT、密码工具、AuthService/UserService（fake 仓储）、鉴权与限流中间件、完整路由（fake 服务）；集成测试（MySQL 仓储、Schema 幂等、AuthService 真实 MySQL、Redis 限流器）由环境变量 `GOIM_TEST_MYSQL_DSN` / `GOIM_TEST_REDIS_ADDR` 门控，未设置时 `t.Skipf`。

### 实际执行的命令与结果

本地隔离环境（不触碰本机 3306 MySQL 与 6379 Redis，数据位于被忽略的 `runtime/`）：

- MySQL 8.0.43 隔离实例：`mysqld.exe --no-defaults --basedir=... --datadir=E:/GoIM/runtime/mysql-data --port=13306 --bind-address=127.0.0.1 --mysqlx=0 ...`，本地 root 密码 `goim-local-dev`；创建 `distributed_im` 与 `distributed_im_test` 两个库，各自执行两次 `sql/init.sql`，均得到 10 张表（幂等）。
- Redis 隔离实例：`redis-server.exe --port 16379 --bind 127.0.0.1 --save "" --appendonly no ...`。

| 命令 | 结果 |
| --- | --- |
| `gofmt -l cmd internal pkg` | 无输出 |
| `go vet ./...` | 通过 |
| `go test -count=1 ./...`（不设集成测试环境变量） | 全部 ok：mapper 1.163s、middleware 0.560s、response 0.614s、router 1.998s、infrastructure/redis 0.513s、model 0.133s、repository 0.532s、service 3.047s、config 0.534s、errcode 0.147s、jwt 0.492s、utils 0.683s；dto/handler/app/infrastructure/mysql/logger 无测试文件 |
| `PATH="/g/mingw64/bin:$PATH" CC="G:/mingw64/bin/gcc.exe" go test -race ./...`（需先 `subst G: 'E:\Compile environment\msys64'`） | 全部 ok（router 25.114s、service 40.927s，其余 1–6s） |
| `go build -o bin/goim.exe .` | 成功 |
| `GOIM_TEST_MYSQL_DSN="root:goim-local-dev@tcp(127.0.0.1:13306)/distributed_im_test?charset=utf8mb4&parseTime=true&loc=UTC&multiStatements=true" GOIM_TEST_REDIS_ADDR="127.0.0.1:16379" go test -v -count=1 ./internal/repository/ ./internal/infrastructure/redis/` | 通过：`TestMySQLSchemaIsIdempotent`、`TestUserRepositoryCRUDAndSearch`、`TestSessionRepositoryLifecycle`、`TestAuthServiceWithMySQLRepositories`（repository ok 0.781s）；`TestRedisRateLimiterIntegration`（redis ok 0.452s） |

真实进程端到端验证：`./bin/goim.exe server --port 18080 --node-id node-01` 连接隔离 MySQL 13306 与 Redis 16379，再执行 `"/e/Compile environment/Python/Python3.8.10/python" runtime/verify_m1.py`（被忽略的本地脚本，仅用标准库 `urllib`），全部检查通过：

- `/healthz` 200 status=ok；`/readyz` 200 status=ready。
- 注册畸形 JSON → 400/10001；大写用户名注册 → 201，响应 `data.username` 已归一化为小写、`id` 为十进制字符串、`nickname` 为 `E2E 用户` 原样保留，响应体无 `password_hash`/`refresh`/明文密码；重复用户名 → 409/12003；过短用户名 `ab` → 400/10001。
- 错误密码登录 → 401/12002；大写用户名 + `device_id` 登录 → 200，返回 `user`/`access_token`/`refresh_token`/`expires_at`，无敏感字段。
- `/users/me` 无 token → 401/11001；伪造 token → 401/11004；合法 token → 200。
- `/users/search?q=...&page=1&page_size=10` → 200，包含自己，无敏感字段，所有 `id` 为字符串；`page=101&page_size=101` → 400/10001。
- 刷新 → 200 且新 `refresh_token` 与旧值不同；旧 refresh 复用 → 401/11004；新 access 调 `/users/me` → 200。
- 登出 → 200 `data=null`；登出后 `/users/me` → 401/11005；登出后 refresh → 401/11005。
- 第二个用户注册（201）+ 登录（200），连续 60 次搜索均 200，第 61 次 → 429/10003。

数据库与日志核对（`mysql.exe --no-defaults -h127.0.0.1 -P13306 -uroot -pgoim-local-dev distributed_im ...`）：

- `users.password_hash` 以 `$2a$` 开头、长度 60，不等于明文；中文昵称 `E2E 用户` 存储正确。
- `user_sessions.refresh_hash` 为 64 位小写十六进制（`^[0-9a-f]{64}$` 匹配 1），登出会话 `revoked_at = 2026-12-25 16:42:48.148`，另一会话 `revoked_at IS NULL`。
- 服务日志（`runtime/logs/m1-server.log`）中未出现密码、`Bearer`/JWT 前缀或 `refresh_token`，无 warn/error 行；访问日志只含 `node_id`/`request_id`/`method`/`path`/`status`/`latency_ms`/`client_ip`。

验证结束后已停止服务进程（`tasklist` 无 `goim.exe`）；隔离 MySQL/Redis 继续运行供后续阶段使用。

### 设计决策

- **注册返回 201 且不签发 token**：按规格注册接口只返回用户 DTO，客户端随后调用登录获取 access/refresh token。
- **用户名规则**：先去首尾空白并转小写，再要求匹配 `^[a-z0-9][a-z0-9_.-]{2,31}$`（3–32 位）；登录同样归一化后查询。
- **密码规则**：按原样校验，Unicode 字符数 ≥ 8、字节长度 ≤ 72（bcrypt 上限）且不全为空白；bcrypt `DefaultCost`；昵称可选，缺省取归一化用户名，最长 64 字符；`device_id` 缺省为 `"unspecified"`，最长 64 字符。
- **Refresh token**：32 字节随机数，无填充 base64url 编码，数据库只存 SHA-256 十六进制；有效期 7 天（`service.RefreshTokenTTL`）；每次刷新轮换并覆盖旧哈希，旧 token 复用或已吊销会话统一返回 401（11004/11005）。`device_id` 与刷新令牌保存在 `user_sessions`，保留会话审计。
- **Access token**：HS256，`uid`/`sid` 为十进制字符串，含 `iat`/`exp`；有效期取 `jwt.expire`（本地 24h）。每次认证都回查 `user_sessions.revoked_at`，保证登出即时生效；同一秒内签发的 access token 可能字节相同（仅秒级时间戳），测试不断言新旧 access token 必须不同。
- **限流**：Redis 固定窗口 Lua 原子计数；中间件在限流器或 Redis 异常时放行并记录 warn，避免因限流组件故障扩大为登录不可用。路由 `SetTrustedProxies(nil)`，客户端 IP 仅取 TCP 对端地址（见下方限制）。
- **`/readyz`**：在原进程状态基础上对 MySQL 与 Redis 做 2s 超时 `Ping`，任一失败返回 503/10004。
- **登出与 WebSocket**：登出已吊销会话并立即使 HTTP 鉴权失败；踢下线相应 WS 连接依赖 M3/M4 的 Redis Pub/Sub `im:kick:{node_id}`，届时接入。

### 剩余事项与限制

- 集成测试覆盖了 MySQL 仓储与 Redis 限流器，但 Kafka、MinIO、Nginx、Docker Compose 尚未接入或验证（M4/M7）。
- 反向代理后的真实客户端 IP：M4 接入 Nginx 时，若继续保持 `SetTrustedProxies(nil)`，按 IP 的注册/登录/刷新限流会把所有经 Nginx 的请求计为同一 IP；届时需在 Nginx 配置与服务端可信代理策略之间做明确选择并更新文档（不新增未在规格中的配置项）。
- 登出仅完成会话吊销；结束对应 WS 连接在 M3/M4 实现前不存在可验证行为。
- 端到端脚本 `runtime/verify_m1.py` 位于被忽略目录，仅作本地实测记录；等价断言已固化在 `internal/api/router/account_test.go` 等单元测试中。
- 本地隔离库 `distributed_im` 中留有 e2e 创建的用户（id 1、2）；无远程仓库，不执行 push。

### 提交

- `d17ef48` feat: add persistence layer and auth primitives
- `af75155` feat: implement account authentication API
- 最新一条 `docs: record M1 progress`（本文件所在提交）

---

## 接管审查与 Monorepo 目录重构（2026-12-26）

### 已完成并验证

- 完整复核既有 7 个提交、目录、源码、SQL、测试与规格差距；审查结果写入 `docs/AUDIT.md`。
- 将原根目录 `cmd/`、`internal/`、`pkg/`、`sql/`、`go.mod`、`go.sum`、`main.go` 迁移到 `server/`；服务端现在可独立执行 `go test ./...`、`go vet ./...` 与构建。
- 建立 `client/qt/`、`api/`、`deploy/`、`scripts/` 顶层边界；添加服务端测试/构建脚本、配置模板与中文入口文档。
- `server/config.yaml` 继续作为唯一本地配置并由 Git 忽略；配置模板单独提交为 `server/config.example.yaml`，模板不含真实凭据。
- 更新 `AGENTS.md`：长期约束中文提交描述、简体中文注释、Repository 接口/私有实现、中文进度与 Monorepo 维护原则。

### 实际执行的命令与结果

| 命令（在 `server/` 执行） | 结果 |
| --- | --- |
| `go test -count=1 ./...` | 迁移后全部现有包通过（包含 mapper、middleware、response、router、repository、service、config、jwt、utils、redis 包测试） |
| `go vet ./...` | 通过 |
| `go build -o bin/goim.exe .` | 成功，产物位于被忽略的 `server/bin/` |

### 剩余事项

- Repository 接口归属与私有实现重构、登录时序侧信道、请求体上限与会话补偿按 `docs/AUDIT.md` 继续独立提交。
- 英文自写注释尚未全部翻译，持续作为接管技术债跟踪。
- 实际开发仍处于 M2 之前；本段不将后续功能标记为完成。

### Repository 接口规范化

- `UserRepository`、`SessionRepository` 接口移至 Repository 层；GORM 实现分别改为包内私有的 `userRepository`、`sessionRepository`，构造函数返回接口，并加入编译期实现检查。
- `AuthService` 与 `UserService` 不再自行声明存储接口，只依赖 Repository 导出的业务契约。
- 实际执行 `gofmt -w internal/repository internal/service internal/api/router/account_test.go` 与 `go test -count=1 ./internal/repository ./internal/service ./internal/api/router`，三个包均通过。

### 认证与 HTTP 边界加固

- 账号不存在时仍执行固定 bcrypt 成本的 dummy 校验，使错误凭据路径具有接近的密码校验成本。
- 登录会话创建后若 JWT 签发失败，服务会补偿吊销该会话；增加失败注入单元测试验证不遗留未吊销会话。
- 普通 JSON API 增加 1 MiB 请求体上限；新增业务码 `10007` 与 HTTP 413 映射，超限请求不会进入用户创建逻辑。
- 实际执行 `gofmt`、`go test -count=1 ./internal/service ./internal/api/response ./internal/api/middleware ./internal/api/router` 与 `go vet ./internal/service ./internal/api/...`，全部通过。

---

## M2 — 好友申请与单聊会话后端

### 完成项

- Repository 新增 `Transactor` 事务边界、`FriendRepository` 与 `ConversationRepository` 接口及私有 GORM 实现；Service 通过事务上下文调用仓储，GORM 类型不越过 Repository 层。
- `FriendService` 实现发送、接受、拒绝、取消、列表与删除好友。接受/拒绝/取消在事务内使用 `SELECT ... FOR UPDATE` 锁定申请并检查操作者身份；接受与创建无序友关系同事务提交。
- `ConversationService` 实现好友校验、唯一有序用户对查询及事务创建 `conversations`、`direct_pairs` 与两名 `conversation_members`；并发创建冲突后读取已提交会话。
- 新增 HTTP 路由：`POST/GET /friends/requests`、`PATCH /friends/requests/:id`、`GET /friends`、`DELETE /friends/:user_id`、`POST /conversations/direct`。DTO 中所有 ID、seq 均为十进制字符串，Mapper 只输出公开用户资料。
- 新增错误码 `13007`（好友申请已处理）及对应 HTTP 409 映射。
- 新增服务层内存仓储测试，覆盖申请生命周期、重复/反向重复申请、越权处理、取消、删除、非好友建单聊、重复单聊及自己/不存在用户边界。
- 新增真实 MySQL 集成测试 `TestFriendAndDirectConversationTransactions`：验证重复申请唯一约束、两个并发 accept 仅一次成功、两个方向并发创建单聊只产生一个会话和两名成员。

### 实际执行的命令与结果

| 命令 | 结果 |
| --- | --- |
| `gofmt -w ...`（本次新增与修改 Go 文件） | 完成 |
| `go test -count=1 ./internal/service` | 通过 |
| 启动隔离 MySQL 8.0.43（`127.0.0.1:13306`、独立 `runtime/mysql-data`）后执行 `GOIM_TEST_MYSQL_DSN=..._test go test -v -count=1 ./internal/repository` | 5 个集成测试全部通过，包含 M1 既有 4 项与 M2 新增 1 项 |
| `go test -count=1 ./...`、`go vet ./...`、`go build -o bin/goim.exe .` | 全部通过，构建成功；`gofmt -l .` 无输出 |

### 接口与文档

- 新增 `docs/API.md`，记录 M0–M2 接口、分页、错误码及好友/单聊请求响应。
- `api/README.md`、根 README 与 `docs/AUDIT.md` 同步更新到 M2 后端状态。

### 剩余事项

- Qt 客户端认证/主窗/会话外壳已作为紧随其后的独立提交实现；仍受本机 Qt 6 缺失阻塞，未完成编译与交互验证。
- 好友列表分页、HTTP 端到端和 Qt 界面交互仍需在 Qt 与完整集成验证中继续补测。
- 消息、WebSocket、Outbox 与 Redis 路由尚未实现，不将 M2 整体标为已完成。

---

## M2 — Qt 客户端工程与认证外壳

### 完成项

- 建立独立 `client/qt/CMakeLists.txt`，声明 Qt 6 Widgets、Network、WebSockets、Sql 与可选 Qt Test 目标；源码按 `protocol/network/managers/storage/controllers/models/ui` 分层。
- `HttpClient` 使用 `QNetworkAccessManager` 异步发送并解析统一响应，`AuthController` 调用真实注册/登录/登出接口；令牌只保存在 `SessionManager` 内存中。
- `LocalStore` 按账号 ID 创建独立 SQLite 文件并初始化四张规格表、唯一约束与外键；尚未接入同步写入流程。
- `LoginWindow` 实现登录/注册切换、密码确认、忙碌态和错误提示；`MainWindow` 实现左侧导航、会话列、聊天区、编辑区与空状态，样式集中在 `resources/theme.qss`。
- 提供协议解析与边界测试源码 `tests/tst_protocol.cpp`，覆盖规范十进制 ID、序号比较、成功/异常响应包络。
- 主界面当前只显示真实模型数据为空时的空状态，不含静态演示消息，也未宣称好友/消息流程已经可操作。

### 实际执行的命令与结果

| 命令 | 结果 |
| --- | --- |
| `cmake -S client/qt -B client/qt/build -DCMAKE_PREFIX_PATH=...` | 失败：系统无 NMake，尚未进入 Qt 检查 |
| 指定 MSYS2 GCC 15.2.0、MinGW Makefiles 与现有 Qt 5.14.2 后重新 Configure | 编译器检测成功，随后在 `find_package(Qt6 REQUIRED ...)` 失败：找不到 `Qt6Config.cmake` |
| 查找 Qt 6 安装 | `qmake6`、`qt-cmake` 不在 PATH；常见目录仅发现 `D:\Workspaces\Qt5.14.2`，未发现 `Qt6Config.cmake` |

### 阻塞与限制

- 未执行 Qt 6 编译、ctest 或 GUI 截图/操作验收；安装 Qt 6 后必须重跑构建并逐项检查实际界面，当前不得标记客户端已构建或界面验收通过。
- 当前只完成 M2 所需认证与主窗外壳；好友申请 UI、真实会话列表和 WebSocket 状态将在后续客户端提交继续实现。

---

## M3 — 持久消息与单节点 WebSocket 后端

### 完成项

- 新增 `MessageRepository`（私有 `messageRepository`），封装消息、Outbox 与可见范围历史查询；扩展会话仓储支持 `SELECT ... FOR UPDATE`、原子推进 `next_seq/last_message`、读取当前成员及单聊对端。
- `MessageService.Send` 在单一事务中锁定会话、核验当前成员与单聊友关系、查幂等键、分配连续 seq、插入 `messages`、推进 `conversations`、绑定一条待发布 `message_outbox`。相同 UUID/会话/类型/正文返回原消息；冲突返回 `15001`。
- 文本消息严格校验：规范 UUID、UTF-8 对象只含 `text`、非空、正文不超过 8 KiB；图片/文件类型在 M7 附件校验前拒绝。
- `MessageService.History` 实现 `after_seq` 向前增量与 `before_seq`/默认最近页，校验有效成员与 `joined_seq` 边界，limit 1–100，返回升序消息与 `has_more/next_seq`。
- 新增 HTTP `GET /api/v1/conversations/:id/messages`。
- 新增 `internal/im.Hub/Client`：本地单用户单连接、原子替换旧连接、`conn_id` 比较式注销、有界 256 帧发送队列、满队列关闭慢连接、唯一写协程、30 秒 Ping、65 秒 Pong/读超时与 32 KiB 入站限制。
- 新增 `/ws` 握手与协议：Bearer 鉴权、`auth.ready`、`message.send`、`message.accepted`、`message.push`、`error`；同一发送者以 20 条/秒 Redis 固定窗口限流（限流器故障记录并放行，不阻塞消息事实源）。
- M3 的 `message.push` 为明确的临时同节点直接投递，不读取 Outbox；Outbox 已保留供 M4 统一切换，M4 必须移除直接投递，禁止双路推送。

### 实际执行的命令与结果

| 命令 | 结果 |
| --- | --- |
| `go test -count=1 ./internal/im ./internal/api/handler ./internal/service` | 通过；包含 Hub 旧连接替换/慢队列测试、WebSocket 双客户端真实 loopback 握手与 accepted/push 测试、消息服务事务/幂等/历史测试 |
| 启动隔离 MySQL 后执行 `GOIM_TEST_MYSQL_DSN=..._test go test -v -count=1 ./internal/repository` | 6 个集成测试全部通过；新增 M3 测试以 20 个并发发送验证 seq 1–20 连续唯一、messages 与 Outbox 各 20、幂等重试同 ID、不同正文冲突与非成员拒绝 |
| `go test -count=1 ./...`、`go vet ./...`、`go build -o bin/goim.exe .`、`gofmt -l .` | 提交前执行，全部通过，格式检查无输出 |

### 剩余与边界

- 当前推送仅覆盖同节点的本地 Hub；离线、跨节点、Kafka 暂时不可用及 Pub/Sub 漏通知恢复尚未实现，不将 M3 以上能力标为通过。
- WebSocket 端到端测试使用 loopback 真实网络与 fake Repository；数据库并发事实源另由真实 MySQL 集成测试验证，二者尚未在同一进程做完整 M8 联调。
- 送达/已读 ACK、重连补发与 Qt 四种同步触发属于 M5；Qt WebSocket 收发将在紧接的客户端提交实现。

---

## M3 — Qt 实时客户端与本地持久化

### 完成项

- 新增 `WsClient`：使用 `QWebSocket` 和 `Authorization: Bearer` 握手，解析 `auth.ready`、`message.accepted`、`message.push`、`error`；连接失败按 1/2/4/8/16/30 秒上限加随机抖动重连。
- 新增 `ChatController`：发送前生成规范 UUID 并先在 SQLite 同事务写入 pending 消息与 `pending_send`；accepted 后绑定 message_id/seq 并删除待发；服务端错误将本地消息标记为 failed，并把 retryable 交给后续重发逻辑。
- `LocalStore` 增加待发/收到/确认写入。推送与历史消息使用 `message_id` 和 `(sender_id, client_msg_id)` 去重；在 SQLite 事务内按 `length(seq), seq` 从当前连续游标检查 `cursor + 1`，存在缺口时不推进 `sync_cursor`。
- 主进程登录成功后建立实时连接，状态信号驱动主窗状态标签；退出时主动断开并清空内存令牌。

### 验证结果与阻塞

- 本机仍只有 Qt 5.14.2，缺少 Qt 6 与 WebSockets/Sql 的 Qt 6 开发包；本提交后未执行 Qt 6 编译、ctest 或 GUI 运行。不得把新增客户端源码标记为构建或交互验收通过。
- 当前主窗尚未把真实会话列表和消息模型接入 UI，因此只完成底层实时客户端、SQLite 持久化和控制器；完整聊天界面随 M5 同步与 M6 联系人/群组界面继续实现。

---

## M4 — Outbox、Kafka、Redis 路由与双节点分发

### 完成项

- Redis 路由模块使用 Lua 原子实现：新 route 返回旧路由；30 秒心跳比较 `conn_id` 后为 90 秒租约续期；旧连接退出比较后删除，不能误删新 route；`im:node:{node_id}` 用 `SET NX PX` 阻止同名活跃实例覆盖，并支持比较式续租/退出清理。
- `im.Router` 在节点 ready 前先领取节点租约并完成 notify/kick 两个 Pub/Sub 订阅；连接重定向先替换 Redis route，再注册本地 Hub；跨节点旧连接收到 `im:kick` 后按 `user_id + conn_id` 关闭；通知投递再次检查目标 conn_id。
- `outboxRepository` 使用 READ COMMITTED 与 `FOR UPDATE SKIP LOCKED` 领取到期/超租约记录；mark publishing 时写随机 claim token、30 秒租约并递增 attempts；发布成功或重试均要求 event_id + publishing + claim token 同时匹配。
- `worker.OutboxWorker` 约 1 秒扫描，Kafka 发布成功才写 published；失败按 1/2/4/8/16/32/60 秒上限加 0–25% 抖动；第 11 次仍失败保留为 failed，不删除数据。
- `kafka-go` Producer 使用 conversation_id 为 key、Hash balancer、RequiredAcks=All、同步确认；Consumer 使用同一 group、`FetchMessage` 与成功处理后 `CommitMessages` 手动提交，暂时错误退避重试同一条记录。
- `worker.Dispatcher` 消费事件后按 message_id 查询 MySQL 权威消息与当前有效成员，验证 conversation/seq 一致，再逐用户查 Redis route 并向目标节点发布轻量通知；离线 route 跳过，格式永久错误记录后提交 offset。
- 目标节点 `WebSocketHandler.EncodeNotification` 按通知再次查询消息并校验用户当前成员与 joined_seq 可见边界，由 Router 按 conn_id 投递 `message.push`。生产装配已移除 M3 直接推送；仅显式不注入 Router 的单元测试保留本地 fallback。
- 登出吊销会话后按当前 route.session_id 匹配发布 kick；错误 session 不关闭当前连接。
- 新增 `deploy/Dockerfile`、`deploy/compose.yaml`、`deploy/nginx.conf`、配置模板与中文准备说明；节点配置位于被忽略的 `deploy/runtime/`，不提交凭据。

### 实际执行与结果

| 验证 | 结果 |
| --- | --- |
| `go test -v -count=1 ./internal/repository`（隔离 MySQL 13306） | 7 个集成测试全部通过；新增 Outbox 测试验证并发 SKIP LOCKED 不重复领取、租约到期接管 attempts 递增、旧 token 失效、publish/retry 状态与字段清理 |
| `go test -v -count=1 ./internal/infrastructure/redis` | route 路由所有权/TTL、节点防重、notify/kick Pub/Sub 3 项使用 miniredis 兼容服务通过；真实 Redis 集成测试因本机二进制无法启动仍跳过 |
| `go test -v -count=1 ./internal/im`、`./internal/worker` | Hub、Router 跨节点替换/kick/通知、Outbox 退避/第 11 次失败/格式错误、Dispatcher 在线筛选/暂时错误重试全部通过 |
| 真实 Kafka 3.5.0 ZooKeeper 模式 + 隔离 MySQL + miniredis 兼容服务：`GOIM_TEST_KAFKA_BROKERS=127.0.0.1:19092 go test -run TestTwoNodesExchangeMessageThroughOutboxKafkaAndRedis ./internal/app` | 通过（5.59s）：两个 App 节点监听不同端口，auth.ready node_id 分别为 node-01/node-02；Alice node-01 发消息，Bob node-02 收到 push；数据库确认 Outbox status=2 |
| `go test -count=1 ./...`、`go vet ./...`、`go build -o bin/goim.exe .`、`gofmt -l .` | 最终提交前执行并通过 |

### 未验证与限制

- 本机 Redis 3.0 Windows 可执行文件启动时报“无效的系统 DLL 重定位 / 共享 SYSTEM DLL 内存范围”，无法作为真实 Redis 进程运行；路由/PubSub 自动测试使用协议兼容的嵌入式测试服务。最终验收仍需在真实 Redis 7 进程或 Compose 中复验。
- KRaft 单 broker 在本机 Windows 临时目录写 `quorum-state` 原子替换被占用而失败，因此 Kafka 自动联调使用同版本 kafka-go 兼容的 ZooKeeper 模式真实 broker；生产 Compose 仍使用 KRaft 3.8 配置但未实际启动。
- Docker daemon 不可用，Compose/Nginx/Dockerfile 未实际部署；`deploy/README.md` 已明确记录，不能视为部署验收通过。
- 双节点测试是两个 App 实例在同一测试进程内运行独立 HTTP/Kafka 消费循环，并通过真实 TCP 互相通信；尚需 M8 用两个独立操作系统进程与真实 Redis/Compose 复验。

---

## M5 — 会话摘要、未读、ACK 与 Qt 统一同步

### 服务端完成项与实测

- `ConversationRepository.ListAccessible` 返回当前用户所有有效成员关系，批量装配会话、单聊对端、最后消息，并按 `max(joined_seq,last_read_seq)` 与 `sender_id != 自己` 计算未读；`GET /api/v1/conversations` 输出完整摘要。
- `MessageService.Ack` 在事务内锁定会话并单调推进 `last_delivered_seq`/`last_read_seq`；较小乱序 ACK 不回退，read 自动保证 delivered 不小于 read，超过 `next_seq-1` 拒绝。
- WebSocket 新增 `message.delivered`、`message.read`，并通过 Redis Pub/Sub 向所有当前在线成员发 `receipt.changed`；离线成员跳过后从会话摘要恢复。
- 实际执行 MySQL 隔离测试 `go test -v -count=1 ./internal/repository`：8 个集成测试全部通过；新增 `TestConversationSummaryUnreadAndMonotonicAckCursors` 验证 3 条未读、最后消息、delivered 不清未读、read=1 后未读 2、read=3 后未读 0、乱序 ACK 不回退及发件人未读为 0。
- 服务层单测 `TestMessageAckCursorsAreMonotonicAndBounded` 与 WebSocket 测试中的 delivered→receipt.changed 路径通过。

### Qt 完成项

- 新增 `SyncManager`：统一入口接收登录、重连后 auth.ready、实时 seq 缺口与 30 秒周期摘要对账。
- 发现请求 in-flight 时只置 dirty 并合并；会话同步最多 3 个并发，同一会话 in-flight 再次触发只标 dirty；所有异步响应比较账号 generation，登出/切换账号后旧回调被丢弃。
- 摘要保存 `joined_seq/last_seq/read_seq/unread`；历史从本地连续游标按 100 条向前分页，`saveIncomingMessage(..., countAsUnread=false)` 不以历史重复累计未读。
- Qt 实现已在 `LocalStore` 事务内基于规范十进制 seq 查找 `cursor+1`，只推进真正连续区间；有缺口不越级 ACK，全部落盘后发送 `message.delivered`。
- 主窗接入真实会话摘要和会话选择/发送信号；消息气泡、失败重试与历史列表视觉仍在后续 UI 工作。

### 验证限制

- 再次执行 CMake Configure 仍在 `find_package(Qt6 REQUIRED ...)` 失败；SyncManager、会话列表接入和 ACK 源码没有编译、ctest 或 GUI 实测，不标记客户端 M5 已验收。
- 服务端真实 Redis 进程依然不可用，回执跨节点只由 Router/Redis 兼容测试覆盖路径；M8 需在真实 Redis/Compose 做 ACK 跨节点端到端复验。

### 提交前回归

- `gofmt -l .` 无输出；`go test -count=1` 覆盖 app、repository、service、全部 API 包、im、Redis、worker、Kafka 封装，全部通过；`go vet ./...` 与 `go build -o bin/goim.exe .` 通过。
- 接入 M5 后再次启动真实 Kafka 3.5.0（ZooKeeper 模式）+ 隔离 MySQL + Redis 兼容测试服务，`TestTwoNodesExchangeMessageThroughOutboxKafkaAndRedis` 通过（1.51s），确认摘要/ACK 改动未破坏 Outbox→Kafka→路由→跨节点 push。
- Kafka 自动测试改为每次使用独立 Topic 与消费组，避免上次已清理测试消息的历史 offset 阻塞新消费组；生产默认 Topic 仍为 `im.message.created`。

---

## M6 — 群组与成员管理后端

### 完成项

- 新增 `GroupRepository` 接口及私有 `groupRepository`，封装群会话行锁、成员行锁、创建/重入/退出、角色更新和成员公开资料聚合。
- `GroupService.Create` 校验名称 1–64 字符、至少邀请 1 人、成员唯一且均存在并启用、总数不超过 100；在同一事务中创建 group conversation、群主成员和普通成员。
- `Invite` 仅允许群主/管理员；持会话行锁，当前成员幂等跳过，新成员或将重入成员 `joined_seq=next_seq-1`，游标同步初始化到该边界，不恢复旧历史。
- `RemoveOrLeave` 实现群主不能未转让退出、普通成员仅能自己退出、管理员仅能移除普通成员、群主可移除管理员/普通成员；`left_seq=next_seq-1` 立即撤销访问。
- `SetRole` 仅群主可设置/取消管理员，禁止修改群主角色。
- 新增 HTTP：`POST /conversations/group`、`GET/POST /conversations/:id/members`、`DELETE/PATCH /conversations/:id/members/:uid`。成员响应只含公开资料、角色与 joined_seq。
- 群消息直接复用 M3/M4 的连续 seq、事务 Outbox、Kafka/Redis 分发和 M5 ACK，不另建群消息通道。

### 实际验证

| 命令 | 结果 |
| --- | --- |
| 隔离 MySQL 上 `GOIM_TEST_MYSQL_DSN=..._test go test -v -count=1 ./internal/repository` | 9 个集成测试全部通过；新增 `TestGroupMembershipRoleAndJoinedSequenceBoundaries` 验证群主/管理员角色、管理员邀请、新成员 joined_seq=1 看不到此前消息、只看到入群后 seq2、管理员不能移除群主、普通成员不能移除管理员、群主不能直接退出、移除后历史拒绝、非成员不能列出成员 |
| `go test -count=1 ./internal/repository ./internal/service ./internal/api/... ./internal/app` | 全部通过 |
| `gofmt -l .`、`go vet ./...`、`go build -o bin/goim.exe .` | 提交前执行并通过 |

### 尚未完成

- 群主转让接口未纳入当前固定 HTTP 契约，因此首版按规格允许的保守策略禁止群主未转让直接退出；转让/解散需后续明确契约后补，不宣称已完成。
- Qt 客户端尚无群创建、成员列表、角色操作和管理界面；后端 HTTP 已可供后续客户端调用。

---

## M7 — 附件上传、消息绑定与鉴权下载后端

### 完成项

- 新增规格固定 MinIO Go SDK 封装（`internal/infrastructure/minio`）：使用自建 endpoint/access key/secret key/bucket/use_ssl，不创建 Bucket、不改写策略、不公开权限；`Ping` 只读检查 Bucket 存在。
- `AttachmentRepository` 接口与私有 GORM 实现支持 pending 创建、本人 ready 标记、失败删除 pending、行锁读取、按上传者/ready/未绑定条件绑定消息。
- `FileService.Upload` 将受限流写入临时文件，同时计算 SHA-256 与真实大小；图片 10 MiB、普通文件 20 MiB，校验安全文件名、内容探测 MIME、图片声明一致性并拒绝可执行内容。随机 UUID object key，与原名/路径无关。
- 上传先写 pending 元数据再上传对象，成功后标记 ready；对象上传失败删除 pending，数据库 ready 失败补偿删除新对象并删除 pending，不留下可引用附件。
- `MessageService` 支持 `image/file` 消息的 canonical `{"attachment_id":"<id>"}`，在事务内锁定并核验本人 ready 未绑定附件，与消息、seq、Outbox 同事务绑定；幂等重试在绑定前命中并返回原消息。
- `FileService.Download`：未绑定只允许上传者，已绑定要求当前消息会话有效成员且 `seq > joined_seq`；Go 服务端流式代理，设置安全 Content-Disposition、Content-Type、Content-Length 与 nosniff，不暴露 MinIO 对象 Key。
- 新增 `POST /api/v1/files/upload`（multipart `file`）与 `GET /api/v1/files/:id/download`；上传路由独立于 1 MiB JSON 限制并保留 Bearer 鉴权。

### 实际验证

| 验证 | 结果 |
| --- | --- |
| `go test -v -count=1 ./internal/service` | 通过；`TestFileUploadBindAndAuthorizedDownload` 验证上传元数据/SHA、未绑定他人拒绝、文件消息绑定、会话成员下载、非成员拒绝、同 UUID 幂等重试；`TestFileUploadCompensatesObjectStoreFailure` 验证对象存储失败补偿删除 pending |
| 隔离 MySQL 上 `go test -v -count=1 ./internal/repository` | 10 个集成测试全部通过；`TestAttachmentMetadataTransactionAndDownloadBoundMessage` 验证真实 attachments 表 pending→ready、他人绑定在事务前拒绝且状态不变、文件消息与附件同事务 bound、成员下载、外部用户拒绝、已绑定附件不可二次绑定 |
| `gofmt -l .`、`go test -count=1 ./...`、`go vet ./...`、`go build -o bin/goim.exe .` | 全部通过，格式检查无输出，服务端构建成功 |

### 验证限制

- 本机没有可用的自建 MinIO 地址/密钥或独立隔离 MinIO，未向任何真实 Bucket 写入测试文件；自动测试使用内存 ObjectStore 替身验证服务事务/补偿/鉴权，真实 MinIO SDK 往返与网络错误分类仍待隔离集成验收。
- Qt 客户端尚无图片缩略图、文件选择、上传/下载进度、失败重试与文件消息气泡；不能把后端附件能力等同于完整客户端文件流程。
- `server/config.yaml` 中 MinIO 仍为占位配置时必须如实视为未连接；文件上传会返回 17001，而不会伪装成功。

---

## M8 — 最终审计记录（未达到完整验收）

- 新增 `docs/VERIFICATION.md`，集中记录 M0–M7 实际验证、命令结果与环境阻塞。
- `docker compose -f deploy/compose.yaml config --quiet` 成功，说明 Compose YAML 语法可解析；`docker info` 因 daemon 命名管道不存在失败，未执行部署。
- 最终状态：服务端 M7 后端可构建、可测试，核心事务与双 App 节点事件流已自动验证；Qt 6 编译/GUI、真实 Redis 7、真实 MinIO、Docker/Nginx 运行、独立 OS 进程故障演练、性能压测及客户端群/附件 UI 未完成。
- 当前不应将项目标记为“功能完整”或“最终验收通过”。下一步优先在具备 Qt 6 + 真实 Redis + 自建隔离 MinIO + Docker daemon 的环境运行 M8 清单，修复实测问题后再关闭最终里程碑。

---

## 环境更新 — Qt 6.10.0 客户端实际构建

- 通过 MSYS2 安装 `mingw-w64-x86_64-qt6-base`、`qt6-websockets`、`qt6-tools` 与 `qt-creator`；`qmake6 -v` 确认 Qt 6.10.0，SQLite 驱动 `qsqlite.dll` 可用。
- 使用 MSYS2 GCC 15.2.0 与 MinGW Makefiles 配置 `client/qt/build-qt6` 成功；`cmake --build client/qt/build-qt6 -j 4` 成功生成 `goim_client.exe` 和 `goim_client_tests.exe`。
- `ctest --test-dir client/qt/build-qt6 --output-on-failure`：1/1 通过，用时 0.86 秒。
- 启动冒烟：`goim_client.exe --server http://127.0.0.1:8080` 运行 3 秒后仍存活，随后由验收脚本正常停止。
- 仍未完成真实登录/注册/主窗鼠标键盘交互、截图、最小尺寸、视觉规范、完整群管理和附件 UI 验收；不能将构建通过等同于完整界面验收。

---

## Qt 客户端功能完善与真实窗口联调

### 完成项

- 新增 `MessageModel` 与 `MessageDelegate`：按 seq 数值排序、pending/accepted 按 client_msg_id 合并，消息气泡区分收发方向、时间与发送/送达/失败状态，长文本换行；失败气泡可点击重试。
- 新增 `ConversationDelegate`：会话行显示头像首字、名称、最后消息预览、时间与未读数；消息发送/收到后立即更新会话摘要。
- 联系人窗口实现用户搜索、好友申请发送、收到申请接受/拒绝、好友列表、删除好友与发起单聊。
- 群组窗口实现搜索选人、创建群聊、成员列表、邀请、移除/退出、设置/取消管理员。
- 聊天编辑器增加附件按钮、上传进度、图片/文件消息下载按钮；客户端先 multipart 上传，再以 attachment_id 发送 WS 消息，下载使用鉴权代理和 `QSaveFile`。
- 新增 WS 认证失效恢复：刷新 token 轮换成功后以新 access token 重新握手；重连同步完成后按原 client_msg_id、原正文/附件重发 pending，永久业务错误留在 failed 状态。
- SQLite 摘要与推送使用数值比较保留较大 last_seq，修复乱序较小 seq 覆盖摘要以及摘要更新未在同一事务内推进游标的问题。
- 注册成功后自动返回登录页并带入用户名。

### 实际编译与测试

```text
cmake --build client/qt/build-qt6 -j 4       成功
ctest --test-dir client/qt/build-qt6          3/3 通过
```

新增 Qt Test：`tst_models.cpp` 验证 client_msg_id 合并、9 < 10 数值排序、失败与进度；`tst_storage.cpp` 验证 pending→accepted、seq3 先到不推进、补 seq2 后游标一次推进到 3、去重与列表。

### 实际窗口交互验收

- 通过窗口自动化在真实运行的 Go 服务端上注册测试账号、自动返回登录、登录进入主窗，状态显示“在线”。
- 使用 API 建立独立单聊测试数据后重新登录，会话摘要与联系人名称正确出现；选择会话发送中文消息，真实 WS accepted 后截图可见右侧消息气泡、“已发送”和时间，会话预览即时刷新。
- 打开联系人窗口搜索已有用户名，服务端返回并显示用户；打开群组窗口，创建群聊与成员管理页控件完整可用。
- 暂未通过真实 MinIO 在 Qt 窗口执行图片上传/下载与大文件进度验收；该后端流程另行使用真实隔离 MinIO 测试。

---

## M8 — 真实 Redis、真实 MinIO、Docker Kafka 与独立进程恢复验收

### 已完成并实测

- **真实 Redis 7+ 服务（用户本机 127.0.0.1:6379）**：
  - `TestRedisRateLimiterIntegration` 通过，验证固定窗口、TTL、并发原子计数与清理；
  - `TestRealRedisRoutesNodeLuaAndPubSub` 在隔离 DB15 通过，验证节点 `SET NX` 防重、route 新旧 conn_id、比较式续租/删除、真实 Pub/Sub 通知；测试使用独立高 ID 与唯一节点名并在结束清理，不影响 DB0 中运行节点。
- **真实 MinIO（MSYS2 安装 MinIO 2025.10.15，隔离 127.0.0.1:19000）**：创建独立 Bucket `im-files-test`，`TestRealMinIOObjectLifecycle` 通过：Bucket 只读 Ping、Put、Open、大小/Content-Type/正文一致性校验、Remove 及删除后再读失败。未写入用户真实 `im-files` Bucket。
- **真实 Docker Kafka 4.1.1（用户当前容器，127.0.0.1:9092）**：
  - `TestSeparateNodeProcessesRecoverOutboxAfterKafkaUnavailable` 通过（10.12s）。
  - 测试构建真实 `goim.exe`，启动 node-01/node-02 两个独立 OS 进程；第一阶段故意配置不可达 Kafka `19099`，真实 WS 发送收到 accepted，Outbox 保留并记录失败重试；停止两进程、清空隔离 Redis DB15 后，以真实 Docker Kafka 重启两个独立进程，Outbox 自动恢复并变为 published(2)；Bob 离线后的 HTTP 历史仍从隔离 MySQL 恢复该消息。
  - `server/config.yaml` 本地忽略配置的 Kafka 地址已由临时 `19092` 修正为当前容器 `127.0.0.1:9092`；正在运行的旧服务需重启后加载。
- **Qt Test**：部署 Qt/MinGW/SQLite 运行库后 `ctest` 3/3 通过；新增模型与 SQLite 游标测试。
- **Race Detector**：通过本地无空格工具链副本修正 cgo PATH 限制后，`go test -race -count=1 ./internal/im ./internal/worker ./internal/service` 全部通过。
- **客户端构建脚本**：新增 `scripts/build-client.ps1`，负责 CMake 配置、编译、windeployqt、复制 MinGW/SQLite 动态库并运行 ctest。

### 仍保留的限制

- Compose 已在隔离项目 `goim-e2e` 与端口 18080 实际启动/验收并清理，详见下节；未触碰用户现有 `kafka` 容器和真实业务数据卷。
- 未执行大规模连接/吞吐/延迟压测；规格中的 1000 连接、100 条/s、P95 ≤300ms 仍是待实测目标。
- 未操作项目所有者真实 MinIO Bucket 或删除真实测试账号；窗口联调使用独立测试账号。

### Compose + Nginx 实际部署验收

- 将 Nginx 宿主机端口改为 `${GOIM_HTTP_PORT:-8080}:80`，Kafka 改为与当前环境一致的 `apache/kafka:4.1.1` KRaft 配置；Dockerfile 固定到本机已有可复现基础镜像 `golang:1.26.7-alpine` 与 `alpine:3.22`，新增 `.dockerignore` 避免把客户端构建产物送入镜像上下文。
- 使用隔离项目名与测试凭据执行 `docker compose -p goim-e2e -f deploy/compose.yaml up --build -d`（`GOIM_HTTP_PORT=18080`）：两个 Go 镜像构建成功，MySQL 8.0、Redis 7、Apache Kafka 4.1.1、goim-node1、goim-node2、Nginx 1.27 全部 Up/healthy。
- `curl http://127.0.0.1:18080/readyz` 返回 HTTP 200，经过 Nginx 连续 12 次新连接请求观测到 `node-01,node-01,node-01,node-02,...`，确认两个节点均接管请求且 `least_conn` 生效。
- 验收后执行 `docker compose -p goim-e2e ... down -v` 完整清理新环境、网络与测试卷；项目所有者原有 `kafka` 容器保持不变。

---

## M8 后续 — Qt 界面专项审查与优化计划（2026-12-26）

- 对当前 Qt 主窗口、消息/会话 Delegate、联系人/群组、文件传输、同步、SQLite 与 UI 状态进行专项审查，实际运行已有 `goim_audit_preview.exe`（虚构数据）检查聊天窗口，确认长文件名/操作按钮重叠、图片缺少缩略图、群名兜底错误、未读角标与摘要拥挤、编辑区高度不合理等可见问题。
- 新增 `docs/QT_UI_OPTIMIZATION.md`，记录问题依据、优先级、独立视觉规范、文件名/后缀/MIME/大小与元数据方案、提示音、消息交互、工程实施阶段和验收清单；本次只做审查与规划，尚未修改客户端或服务端实现。
- 实际执行 `ctest --test-dir client/qt/build-qt6 --output-on-failure`：3/3 通过（0.20 秒）。现有测试尚不能覆盖完整 GUI、文件布局与提示音。
- 未检测到本机 8080/8081/8082 监听服务，Docker API 管道访问被拒绝；本轮未执行真实 Alice/Bob 登录、跨节点聊天或文件传输，未触碰真实 MinIO Bucket，后续按优化文档 UI-01 至 UI-07 分阶段实施并实测。

## M8 后续 — UI-01 基础正确性

### 已完成并验证

- 会话列表优先显示群名称，空群名使用“未命名群聊”，不再把群记录错误显示为“未命名会话”；新增按会话 ID 定位模型行的能力，同步摘要刷新后恢复当前选中行。
- 会话列表先测量时间与未读徽标实际宽度，再从摘要可用宽度中扣除并省略；`99+` 不再覆盖摘要或右侧时间。
- 消息气泡与附件卡片共用同一套 `MessageLayout` 测量结果。文件/图片的名称、大小、进度、操作按钮与消息元信息分别布局，长文件名在独立卡片中省略，操作区不再覆盖文件名或状态。
- “设置”与退出登录拆分为两个动作；设置窗口通过 `QSettings` 保存 Enter/Ctrl+Enter 发送方式和退出确认偏好。退出登录默认要求确认。
- 文本消息只有在 SQLite 已成功写入本地 pending 后才清空当前会话草稿；失败时保留原稿。会话切换会保存并恢复对应草稿，账号变化时清空选中态、草稿和未读 UI 状态。
- 消息列表不再在每次模型重置或插入后强制滚到底部：首次打开会话滚到底部，用户阅读历史时按消息序号和像素偏移恢复锚点，仅当原先接近底部时跟随新消息。
- 输入框在中文输入法候选窗口显示期间不提交消息；发送快捷键读取用户设置。
- CMake 升为显式 Qt 6.8+ 与 `qt_standard_project_setup`；客户端没有 `.ui` 文件，因当前 MSYS2 `uic.exe` 无法启动而关闭未使用的 `AUTOUIC`。客户端部署脚本补齐 `Qt6Gui` 依赖的 MinGW 图形动态库，使 Widgets 测试可独立运行。
- 新增 `tst_delegates.cpp`，验证长文件名附件卡片各区域不重叠、元信息位于气泡外且视图范围有效，并验证长摘要/未读/时间的会话行可正常绘制；模型测试新增群名称与行定位用例。

### 实际执行命令与结果

| 命令 | 结果 |
| --- | --- |
| `.\scripts\build-client.ps1` | 配置、编译、部署成功；`ctest` 4/4 通过（约 1.30 秒） |
| `qt_review_lint.py --summary --diff=HEAD`（工作区差异，508 行） | 0 findings |
| 对新增 SettingsDialog 与 Delegate 测试单独执行 Qt 审查 linter | 0 findings |
| `git diff --check` | 无输出 |

### 提交与后续

- 提交：`fix(client): 修复Qt界面基础布局与草稿状态`。
- 下一阶段为 UI-02：补齐服务端授权附件元数据，并统一实时推送、历史同步、SQLite 合并与安全下载流程。

## M8 后续 — UI-02 附件数据闭环

### 已完成并验证

- 服务端消息读取契约增加向后兼容的可选 `attachment`：包含 `id/file_name/mime/size_bytes`，写入协议仍为 `{"attachment_id":"..."}`，不接受客户端伪造 MIME、名称或大小。
- `AttachmentRepository.FindBoundByMessageIDs` 按消息 ID 一次批量读取已绑定附件；消息历史、会话摘要最后一条消息、定向实时推送与幂等发送读取结果统一补充授权元数据。响应不包含对象 Key、URL、SHA-256 或 MinIO 凭据。
- `MessageResponse`、Go Mapper 和 `docs/API.md` 同步更新；新增 Mapper 防泄漏测试、服务层历史/幂等附件元数据断言与真实 MySQL 仓储集成断言（本机 13306 未启动，本轮运行普通测试时会跳过环境门控用例）。
- Qt 新增统一 `parseMessageObject`，WebSocket push 与 HTTP 历史共用同一解析，不再分别丢弃附件名称、MIME、大小；会话摘要对图片/文件显示真实类型与文件名。
- SQLite 增量迁移到 `user_version=2`，为 `local_messages` 增加附件 ID、名称、大小、MIME 与本地路径列，并兼容 v1 旧库回填；补拉、重复 push 与 accepted 合并不再清空已有元数据或让发送状态倒退，自身历史确认会清除遗留 `pending_send`。
- 上传成功后以服务端内容探测得到的 MIME 决定图片/文件类型，修复 WebP 仅按扩展名漏判；附件大小、名称和 MIME 在重新登录与历史同步后仍可恢复。
- 下载保存名经过 basename、非法字符、Windows 保留设备名、尾随点和长度限制处理；同名文件自动生成不覆盖名称并保留组合后扩展名。下载写入逐次检查返回值、校验实际字节数，失败取消 `QSaveFile`；下载完成只更新本地映射并提示已保存，不再自动调用外部程序。
- 新增协议/文件名与 SQLite 合并、迁移测试，覆盖授权附件解析、长中文文件名、路径穿越、保留设备名、同名归档文件、v1 迁移、本地路径恢复与状态单调。

### 实际执行命令与结果

| 命令 | 结果 |
| --- | --- |
| `go test -count=1 ./...` | 全部包通过 |
| `go vet ./...` / `gofmt -l .` | 通过 / 无输出 |
| `cmake --build client/qt/build-qt6 -j 4` | 成功 |
| `ctest --test-dir client/qt/build-qt6 --output-on-failure` | 4/4 通过，约 1 秒 |
| Qt 审查 linter（工作区 549 行及新增 FileNames 文件） | 0 findings |
| `git diff --check` | 无输出 |

### 提交与后续

- 提交：`feat(client): 补齐附件授权元数据与安全下载`。
- 本机隔离 MySQL 13306 未监听，因此新增真实仓储集成断言未在本轮重新执行；普通单元测试与编译路径均通过。
- 下一阶段为 UI-03：消息状态单调、去重、未读与真实已读 ACK、增量会话排序和账号异步回调隔离。

## M8 后续 — UI-03 消息可靠体验

### 已完成并验证

- `MessageModel` 改为按权威 `message_id` 或 `(sender_id, client_msg_id)` 合并，两个发送者复用同一 UUID 不再互相覆盖；新消息按十进制 seq 数值定位插入，pending 收到 accepted 或历史补拉导致位置变化时使用 `beginMoveRows/endMoveRows`，不再默认追加或只发错误行信号。
- 消息状态合并单调：补拉得到的 `received` 不会覆盖本机 `accepted/delivered/read`，accepted 不会把已送达/已读降级；本地持久化、失败重试、进度与账号级复合键保持一致。
- WebSocket 新增 `receipt.changed` 解析；单聊中对方真实 delivered/read 回执会按 seq 单调更新自己已发送消息为“已送达/已读”，群聊首版不虚构全员送达清单。
- `LocalStore::saveIncomingMessage` 返回是否首次插入；只有首次落盘的新对方消息才增加未读。重复 push、历史回放和自己的消息不重复累计未读。
- `ConversationModel::replace` 改为按会话 ID 增量插入、删除、移动与更新；`last_seq` 较旧的摘要不能回退最后消息和时间，较低 `last_read_seq` 的旧响应不能把已读角标重新变为未读。新消息使会话按最近活动移动到正确位置并保持当前行 ID。
- 新增统一确认路径：消息首次落盘后按 SQLite 连续游标发送 `message.delivered`；当前会话位于前台、窗口已激活且未最小化时，再本地清未读并发送 `message.read`。切换会话、应用重新激活、重连同步完成后都会走同一路径，不直接拿服务端聚合游标冒充新设备本地游标。
- `ChatController` 上传/下载异步回调绑定账号代次；仅同一账号 token 刷新不取消任务，退出或切换账号后的旧进度、成功与失败回调均被忽略，不再污染下一账号界面。
- 新增模型测试覆盖复合键碰撞、accepted 跨序移动、Received 不降级、delivered/read 单调、会话增量重排、乱序摘要拒绝、已读后旧摘要不回退未读；SQLite 测试新增已读事务返回验证。

### 实际执行命令与结果

| 命令 | 结果 |
| --- | --- |
| `cmake --build client/qt/build-qt6 -j 4` | 成功 |
| `ctest --test-dir client/qt/build-qt6 --output-on-failure` | 4/4 通过 |
| Qt 审查 linter（工作区差异 588 行） | 0 findings |
| `git diff --check` | 无输出 |

### 提交与后续

- 提交：`fix(client): 强化消息状态与同步可靠性`。
- 下一阶段为 UI-04：统一窗口视觉 token、导航与头像、消息分组和时间分隔、紧凑编辑器、搜索入口与连接状态层级。

## M8 后续 — UI-04 主窗口视觉与信息层级

### 已完成并验证

- 左侧导航改为项目自绘的统一线性图标（消息、联系人、群组、设置、退出），保留 tooltip、`accessibleName`、选中背景与键盘焦点；底部显示当前账号和独立连接状态。
- 会话栏新增只过滤当前本地会话名称与摘要的搜索框，不查询服务器历史正文；空结果与真实无会话使用不同提示，过滤时保留源会话 ID。新增 `ConversationFilterModel` 及名称/摘要过滤测试。
- 聊天头部同步状态、导航连接状态、编辑器操作/上传下载反馈拆成独立区域，避免下载提示覆盖断线提示、一次 HTTP 成功伪装实时在线。
- 消息 Delegate 增加接收/发送头像、日期与 5 分钟时间分隔；文件/图片头像与文本布局保持同一套测量结果，长消息、长名称和窄窗口不会越过气泡或头像区域。
- 发送区收紧到约 132–156 px，文本编辑区 54–96 px，聊天记录区成为主体；空聊天页移除面向开发者的同步实现说明，改为用户可执行指引。
- 继续使用蓝灰 palette 与 3–6 px 克制圆角：补充会话搜索、连接在线、同步状态、操作状态和编辑器焦点样式，没有引入品牌素材、表情图标、渐变或重阴影。
- 新增 `goim_client_window_tests`：以真实模型和 Delegate 构造 1100×740 主窗口，实际显示、点击会话并生成截图；加载正式 `theme.qss` 后人工检查 `runtime/ui-review.png`，确认导航、搜索、群名、99+ 未读、长摘要、头像、时间分隔、长文件名卡片、独立状态和紧凑编辑器无重叠或越界。

### 实际执行命令与结果

| 命令 | 结果 |
| --- | --- |
| `.\scripts\build-client.ps1` | 配置、编译、部署成功；`ctest` 5/5 通过（约 1.21 秒） |
| 带 `GOIM_UI_PREVIEW_PATH` 运行主窗口测试 | 通过并生成 `runtime/ui-review.png`，实际查看无布局重叠 |
| Qt 审查 linter（工作区差异 254 行及新增过滤/窗口测试） | 0 findings |
| `git diff --check` | 无输出 |

### 提交与后续

- 提交：`feat(client): 优化主窗口导航与消息视觉层级`。
- 下一阶段为 UI-05：独立文件传输任务、并发进度/取消/重试、本地缓存映射、图片缩略图与预览。

## M8 后续 — UI-05 文件与图片体验

### 已完成并验证

- 上传在 HTTP 请求前先创建会话内本地卡片，显示真实文件名、MIME 预检类型、大小和 0% 进度；每个文件按 `client_msg_id` 独立更新，失败保留卡片并可用同一 UUID 重试，不再依赖一个全局上传进度条。
- 下载按附件 ID 独立显示进度和“取消/另存为/打开”；用户取消会中止对应 `QNetworkReply`，排队任务可直接移除，其他传输不受影响。手动下载仍通过“另存为”选择目标，下载完成不自动打开文件。
- 上传与下载各自使用最多 3 个并发任务的有限队列；重复点击同一任务不会重复入队。账号切换、退出登录会中止全部请求并清空队列，旧账号回调由代次校验丢弃。
- 图片消息在预览缓存缺失时通过现有鉴权代理按需下载到当前账号隔离的 `CacheLocation/accounts/<uid>/attachments`，随后由 `ThumbnailManager` 在 Qt 线程池中按内容探测尺寸、限制最大 12000 维/4000 万像素、缩放到 480×360 内并保存 PNG。GUI 线程只加载受限的小缩略图。
- 图片卡片显示按比例缩略图、文件名、大小和已缓存状态；缩略图可点击进入独立预览窗口，卡片动作改为“另存为”并继续走服务端鉴权代理。缓存逻辑同时覆盖本机发送图片、远端实时图片和重新登录后的历史图片。
- 文件卡片在传输中显示“取消”，失败上传显示“重试”；消息模型保存每张卡片的传输方向与进度，重复 push 不会清掉正在进行的下载状态。
- 新增模型传输状态测试、图片 Delegate 几何/绘制测试、主窗口带缩略图截图测试与线程池缩略图测试；正式 QSS 下实际查看 `runtime/ui-review.png`，图片与长文件卡片均无重叠。

### 实际执行命令与结果

| 命令 | 结果 |
| --- | --- |
| `.\scripts\build-client.ps1`；随后增量构建与 `ctest` | 6/6 通过，含协议、模型、Delegate、主窗口、缩略图与 SQLite |
| `tst_mainwindow` 生成并人工查看 `runtime/ui-review.png` | 文本、文件、图片卡片布局清楚，缩略图比例正确 |
| Qt 审查 linter（工作区 625 行及新增 ThumbnailManager/ImagePreviewDialog/测试） | 修正 1 处容器 `.count()` 建议后为 0 findings |
| `git diff --check` | 无输出 |

### 提交与后续

- 提交：`feat(client): 完善文件图片传输与缩略图体验`。
- 本轮使用本地合成图片验证线程池与 GUI 渲染；受当前环境限制，未在真实 MinIO Bucket 上重新执行 Alice/Bob 双端文件 GUI 验收，仍保留为 M8 实测项。
- 下一阶段为 UI-06：联系人/群组工作区、角色化成员管理、设置页和发送/接收提示音。

## M8 后续 — UI-06 联系人群组、设置与提示音

### 已完成并验证

- 群成员管理不再展示或要求输入群会话 ID、邀请用户 ID；只从聊天头部“群成员”进入，当前群聊上下文由程序维护，备用入口明确提示从群聊顶部打开。
- 邀请成员改为按昵称/用户名搜索并多选，移除成员与“退出群聊”拆成不同动作并分别确认；群主退出在现有契约下禁用并保留服务端权限裁决。
- 成员列表只显示昵称、用户名、角色和“我”标记；根据当前账号角色与所选成员角色启用“设为管理员/取消管理员/移除成员”，不再让普通成员看到可执行假操作。
- 设置窗口保留发送快捷键与退出确认，并新增发送提示音、接收提示音和音量偏好；设置保存在本机 `QSettings`，不携带密码或聊天内容。
- 新增 `SoundManager`：自己本地消息首次创建后播放一次发送反馈；对方消息首次落盘后播放接收反馈；历史补拉、重复 push、重试重发不响，700 ms 内高频接收通知聚合。
- 当前 MSYS2 Qt 安装没有 `Qt6Multimedia`，因此提示音回退到 Qt 的系统标准反馈音且聊天主体不依赖该模块；发送/接收开关与零音量静音生效，音量值持久化但不能独立调节系统反馈音，后续安装 Multimedia 后可替换为受控 WAV `QSoundEffect`。
- 联系人页已核对：搜索、申请、好友与发起单聊均按昵称/用户名操作；删除好友继续显示“历史保留、不能继续新发消息”的确认说明，未在常规列表暴露用户 ID。

### 实际执行命令与结果

| 命令 | 结果 |
| --- | --- |
| `.\scripts\build-client.ps1` | 配置、编译、部署成功；`ctest` 6/6 通过（约 1.6 秒） |
| Qt 审查 linter（工作区差异 149 行及新增 SoundManager） | 0 findings |
| `git diff --check` | 无输出 |

### 提交与后续

- 提交：`feat(client): 优化群组管理设置与消息提示音`。
- 下一阶段为 UI-07：全量回归、启动冒烟、文档核对、工作区与提交检查，并汇总仍需真实基础设施完成的验收项。

## M8 后续 — UI-07 回归验收与交付状态

### 已完成并验证

- 复核 UI-01 至 UI-06 的提交边界、源码差异、API 文档、进度文档与最终工作区；所有阶段均有独立中文提交，未改写历史、未推送。
- 服务端最终执行 `go test -count=1 ./...`，全部包通过；`go vet ./...` 通过，`gofmt -l .` 无输出。
- Qt 最终执行 6 组测试：协议/文件名、消息与会话模型、Delegate、实际主窗口截图、线程池缩略图、SQLite 迁移与元数组合并，6/6 通过。
- `goim_client.exe --server http://127.0.0.1:65530` 在部署目录实际启动，3 秒后进程仍存活，随后正常停止；冒烟不依赖外部服务。
- `runtime/ui-review.png` 使用正式 QSS、真实模型与 Delegate 生成并人工查看：群聊/单聊名称、99+ 与 3 未读、长摘要、文本换行、文件卡片、图片缩略图、头像、时间分隔、导航和紧凑编辑器均无重叠。
- Qt 审查 linter 对各阶段新增/修改 C++ 最终均为 0 findings；`git diff --check` 无问题。

### 当前仍需真实外部环境/后续范围

- 本机隔离 MySQL 13306 未监听，UI-02 新增的真实仓储集成断言本轮未重新执行；服务端普通测试和编译已通过。
- 当前 Qt 包缺少 `Qt6Multimedia`，提示音采用系统标准声音回退；音量值保存但不能按应用独立调音量，后续安装 Multimedia 后可替换为授权 WAV `QSoundEffect`。
- 未在本轮连接真实 MinIO Bucket 做 Alice/Bob 窗口级图片/文件上传下载实测；缩略图、文件卡片、长度限制与线程池已用合成文件验证，真实双端 GUI 文件验收仍必须补跑，不能标记已通过。
- 规格中的 1000 连接、100 条/s、P95 ≤300ms 性能压测仍未执行；单实例 MySQL/Redis/Kafka/Nginx 不宣称生产级高可用。
- 群主转让/解散仍按现有固定契约未实现；群主退出在界面禁用并由服务端规则裁决。

### 最终 Qt 回归命令与结果

| 命令 | 结果 |
| --- | --- |
| `go test -count=1 ./...`（`server/`） | 全部通过 |
| `go vet ./...`（`server/`） | 通过 |
| `ctest --test-dir client/qt/build-qt6 --output-on-failure` | 6/6 通过（约 5.23 秒，含多轮运行波动） |
| 客户端启动 3 秒冒烟 | 进程存活，随后停止 |
| `git status --short --branch` | 仅本次文档更新前为干净；最终文档提交后再次检查 |

### 最终结论

- UI-01 至 UI-07 的代码与当前可执行验证已完成，客户端不再保留界面优化文档中会直接导致误退出、重叠、草稿丢失、重复未读、假状态或全局传输进度的实现缺口。
- 真实 MinIO 双端文件 GUI 验收、性能压测和 Qt Multimedia 独立音量属于环境/后续增强限制，按规格继续如实保留为未验证项。

## Qt 主窗口 V2 高保真设计稿（待确认，不修改实现）

- 用户反馈 V1 与微信桌面端观感差距较大后，先输出视觉设计稿，不直接改 Qt 源码。
- 新增 `docs/design/qt-main-v2.html`、实际 1440×900 渲染图 `docs/design/qt-main-v2.png` 与 `docs/design/qt-main-v2-spec.md`。
- 设计方向：68 px 深色工具轨、300 px 浅灰会话列表、浅灰聊天区、小圆角方形头像、白色对方气泡、柔和绿色本人气泡、轻量文件/图片卡片、弱化编辑器与绿色发送分组；保留 GoIM 名称和自绘图标，不使用品牌素材。
- 使用本机 Chrome 无头模式成功渲染 PNG，并实际查看两轮成品；修正了新消息悬浮提示遮挡发送按钮的问题。最终稿发送区、消息区、文件/图片卡片和未读状态无遮挡。
- 本轮只新增设计文档与预览，不修改 `client/qt/` 实现，等待用户确认设计方向后再落地 Qt Widgets/QSS。

## 用户体验修订 — 去边框、真实头像、柔和提示音与联系人工作区

- 图片消息不再绘制外层消息气泡边框、文件名、大小、保存状态或“已读/已送达”文字；图片按真实缩略图宽高比贴合显示，点击缩略图进入预览，悬停时才显示“另存为”，传输中显示进度与取消。文件卡片也去掉外框，只保留轻量白底与操作区。
- 文本/文件/图片消息不再在聊天流显示 accepted/delivered/read 文案；仅发送中与失败重试仍提供必要状态，时间由分隔行表达。
- 服务端新增真实头像上传与鉴权读取：`POST /users/me/avatar`（PNG/JPEG/GIF/WebP，最大 5 MiB，MinIO 随机 Key）和 `GET /users/{id}/avatar`；客户端 `AvatarManager` 按用户 ID 缓存头像，当前账号、会话列表和消息头像均使用真实图片，未设置头像时才显示中性占位。
- 设置页新增“更换头像”；上传成功后刷新当前账号及会话/消息头像。contacts/groups 仍保持名称优先，不将内部 ID 作为普通头像文字。
- 提示音改为运行时合成的原创柔和双音 WAV：发送为 620/780 Hz 短音，接收为 520/660 Hz 略长音，按设置音量缩放 PCM 振幅；Windows 使用内存 WAV 异步播放，非 Windows 保留系统声音回退。
- “联系人”不再弹出独立窗口：`ContactsDialog` 改为嵌入主窗口内容区的联系人工作区，好友列表、好友申请、搜索在该工作区展示；发起单聊后切回会话工作区。群组管理仍可从导航打开。

### 验证

- `server/`：`gofmt`、`go test -count=1 ./...` 通过。
- `.\scripts\build-client.ps1`：Qt 重新配置、编译、部署成功，6/6 测试通过。
- 重新生成 `runtime/ui-review.png` 人工检查：图片消息无外框、无已读文字，文件卡片无外框；联系人工作区代码已通过编译测试，真实头像上传/读取需在配置实际 MinIO 后做双端界面复验。

## M8 后续 — P0-01 WebSocket 认证生命周期加固

- 认证 Principal 携带 JWT 与 session 两者中较早的到期时间；WebSocket 到期主动关闭，空闲连接每 30 秒复验账号、会话和 Redis 路由，业务帧在处理前再次复验，避免吊销或踢线漏通知后仍发消息/ACK。
- 消息处理与限流使用连接派生的有界 context；连接结束取消定时复验和心跳，不新增协议类型，也不改变客户端重连和刷新逻辑。
- 新增真实 loopback WebSocket 回归测试：空闲连接到期、会话吊销后发送、空闲吊销漏通知、全局路由替换漏通知，以及旧连接退出不误删新 route；认证有效期断言同步更新。
- 实测：`go test -count=1 ./internal/api/handler ./internal/service ./internal/im ./internal/api/middleware`、`go test -count=1 ./...`、`go vet ./...`、`go build -o <临时目录>/goim-p0-review.exe .` 均成功；使用现有 G: MSYS2 映射运行 `go test -race -count=1 ./internal/api/handler ./internal/im ./internal/service` 三包均通过；`git diff --check` 通过。
- 外部 MySQL/Kafka/Redis/MinIO 集成测试未启用，本次新增路由测试使用隔离 miniredis；后续 P0-02 修复群聊摘要可见边界，P0-03 加固节点租约。
- 首次暂存因 `.git` 写权限不足失败。后续针对同一工作区重新运行 `go test -count=1 ./...`、`go vet ./...` 与 `git diff --check`，均通过。

## Qt 桌面端四屏结构稿

- [四屏交互稿](design/qt-workflows-draft.html) 和 [总览图](design/qt-workflows-draft.png) 覆盖登录与注册、会话聊天、联系人与好友申请、群聊与成员管理。总览可切换到单屏，所有账号、消息和附件均为示例。
- 聊天采用工具栏、会话列表和消息区三栏布局。未读数放在会话列表，附件和失败重试保留在相关消息旁。联系人在同一工作区处理好友与申请，群成员使用保留聊天上下文的右侧面板。
- 使用本机 Chrome 无界面模式渲染 1600×1080 总览并查看四屏，检查输入框、会话标题、消息操作和成员列表的排布。
- 内嵌脚本通过 `node --check`。Chrome `--headless --dump-dom --window-size=800,730` 对原型副本执行断言，通过四屏窄屏排列、登录与注册切换、会话筛选、回车发送、失败重试、联系人发起单聊、好友申请数量与群成员权限入口检查。
- 本阶段评审布局与交互。配色、头像、图标和细节样式待下一轮深化，Qt Widgets 与后端实现未修改。

### 注册头像结构稿

- 注册页增加选填头像，支持从本机选择、方形预览、更换和移除。保留默认占位头像，并按现有头像接口的格式和大小限制给出即时反馈。预览在浏览器本地生成，原型不发送图片。
- 内嵌脚本通过 `node --check`，Chrome 无界面模式验证了有效图片预览、更换和移除、超限或不支持的格式保留旧预览，以及返回登录后隐藏头像入口。已重新渲染并检查显示注册态的 1600×1080 总览。

### 聊天主界面高保真稿

- [可操作原型](design/qt-main-hifi.html) 与 [1440×900 预览](design/qt-main-hifi.png) 描述聊天主界面。原型使用示例群聊、账号和文件卡片，在本地演示搜索、切换会话、草稿、图片预览、群成员侧栏及发送重试。Qt 客户端与后端源码未修改。
- 工具栏 68 px、会话栏 294 px，聊天标题区 68 px、编辑区 143 px。列表把会话名、摘要、时间和未读数排列在固定位置。文件卡和图片保留在消息流内，群成员侧栏从聊天头部打开。900 px 窄窗采用覆盖式侧栏，避免继续压缩编辑器。
- 参考 OurChat 的 Qt 聊天布局，以及 Qlementine 的控件边框和悬停、按下、焦点、禁用状态。使用 GoIM 自有图标与青绿色调。 [OurChat 客户端](https://github.com/flyjay123/OurChat/tree/main/Client) · [Qlementine 主题文档](https://oclero.github.io/qlementine/theme/)
- 通过 `node --check`。使用 Chrome `--headless --screenshot --window-size=1440,900` 生成预览并查看成图，使用 `--headless --dump-dom --window-size=900,600` 对原型副本验证窄屏、图片和附件预览、群成员、搜索、草稿、回车发送、重试与重连状态。

### 用户自选注册头像

- [注册页预览](design/qt-register-avatar.png) 将“从本机选择头像”放在注册资料上方。用户选择自己的图片后可预览、更换或移除。未选择时使用中性占位。原型在本地预览，正式注册上传仍待接入。
- 撤下聊天高保真稿中的生成头像和照片。聊天原型使用中性头像占位，仍可选择本地图片并预览。
- 两份原型通过 `node --check` 和 Chrome 无界面交互复验，验证注册头像选择、预览、更换、移除和格式大小校验，以及聊天选择本地图片预览。已更新注册单屏、四屏总览和聊天设计截图。

### Qt 注册可选个人头像

- 接入本地选图、居中预览、更换与移除。提交经过校验的原图快照，未选择时沿用原注册请求。注册成功后用隔离的临时登录会话核验用户 ID 并上传头像，随后请求注销。头像失败仍回登录页并提示可在设置补传。
- `cmake --build client/qt/build-qt6 -j 4` 成功。指定 Qt 插件目录和 `QT_QPA_PLATFORM=offscreen` 后执行 `ctest --test-dir client/qt/build-qt6 --output-on-failure`，7/7 通过。运行 `goim_client_registration_tests.exe` 并检查注册窗口截图，覆盖格式、大小、移除、原始内容保留，以及回环 HTTP 注册、登录、身份不匹配、上传成功和失败分支。
- 本机未安装 Qt WebP 插件，注册页仅显示可解码的 PNG、JPEG、GIF。没有写入真实服务或 MinIO，实际对象存储及注销结果仍需集成验收。

### Qt 聊天主界面与群成员侧栏

- 落地 68 px 深色导航、默认 294 px 会话栏、68 px 标题栏与 143 px 编辑区。统一头像居中裁切与缺省图标、未读数、气泡和文件操作，按进入会话时的已读序号显示新消息分隔。修正图片预览抢占另存为和取消按钮点击的问题。
- 接入 Ctrl+K 搜索、联系人入口与独立图片按钮。使用现有群成员接口显示昵称、人数和可搜索侧栏，窄窗覆盖、宽窗并排。保留既有管理窗口，过滤其他会话的返回结果。无服务端契约变更。
- `cmake --build client/qt/build-qt6 -j 4` 成功。分别以 Qt offscreen 和 Windows 原生平台运行 `ctest --test-dir client/qt/build-qt6 --output-on-failure` 均为 7/7 通过。检查注册、1240×760 聊天和 900×600 侧栏的 Qt 窗口截图，包含 Windows 125% 缩放。测试覆盖搜索、成员过滤与失败重试、跨会话草稿、Esc 收起、图片按钮命中和账号清理。
- 窗口测试采用本地样例数据。本轮未连接真实群聊或执行跨节点收发，未对真实 MinIO 做上传验收。

### 服务端架构与消息设计导读

- 新增 [服务端导读](SERVER_DESIGN.md) 和根目录 README 入口。以一条跨节点消息串起发送事务、幂等、Outbox、Redis 路由、回执补拉、群成员边界和附件授权。文档仅使用 Markdown 和内嵌 Mermaid，不修改程序或接口。
- 在 `server/` 执行 `go test -count=1 ./...`、`go vet ./...`、`go build ./...`，均通过。未启用外部服务集成测试，文中的双节点与故障演练结论引用既有验收记录。
- 使用 `node --input-type=module` 调用 Mermaid 11.17.2 的 `parse` 和 `render`，5 个流程图均通过解析和 jsdom 结构检查。测试使用模拟尺寸，未验证各 Markdown 阅读器中的实际排版。消息 JSON 解析成功，25 处相对链接目标均存在。
- 代码走读发现会话摘要的最后一条消息预览可能跨越入群边界。已在导读第 6 节标记，尚未通过集成场景确认。

### 服务端导读修订 · Outbox 与 Kafka 设计

- 重写 [服务端设计](SERVER_DESIGN.md)。第 2 节比较双写失败场景、任务分表与租约接管，第 3 节解释事件内容、分区与消费组、手动提交和重复通知。原有群聊预览风险移至第 7 节，仍待验证。本次仅改文档。
- 在 `server/` 用 `go run ./bin/check_doc_kafka_42.go` 临时调用本项目 kafka-go v0.4.49 的 `Hash.Balance` 和 `RangeGroupBalancer.AssignGroups`。分区 0 到 5 下，会话 42、43、44 分别映射到 5、4、5，示例成员 A、B 各分配三个分区。临时文件已清理。这是本地函数验证，未连接 Kafka。
- `go test -count=1 -v ./internal/worker ./internal/service ./internal/im`、`go test -count=1 ./...`、`go vet ./...`、`go build ./...` 均通过。未启用外部服务集成用例。使用 `node --input-type=module` 调用 Mermaid 11.17.2 和 jsdom，6 张流程图通过解析与模拟尺寸下的结构检查，两段 JSON 和 32 处文件链接及文内锚点校验通过。

### Qt 浅蓝主题与 Fluent 图标

- 按已选定的 Windows 11 Fluent 控件风格和简约蓝色方案，保留 Qt Widgets、原生窗口、会话模型与自绘消息列表。使用 QPalette、共享颜色和 QSS 统一登录、注册、聊天、联系人、群组与设置。将编辑器和底部操作栏合并为 124 px 输入区，Tab 可切换到发送按钮。
- 加入 Qt SVG 模块并嵌入 15 个 Microsoft Fluent System Icons 及 MIT 许可。导航选中时使用填充图标，缺省个人头像按用户 ID 使用稳定的占位色。继续优先展示用户自行上传的头像。
- 使用本机安装的 `build-fluentqt-gui` 技能核对列表、输入和图标规范。继续使用原有窗口与控件，未迁移到 FluentQt 窗口框架。当前版本固定浅色，无独立深色模式或 Mica 效果。
- 执行 `cmake --build client/qt/build-qt6 -j 4` 成功。在 offscreen 和 Windows 原生平台分别运行 `ctest --test-dir client/qt/build-qt6 --output-on-failure`，两次均为 7/7 通过。使用 `GOIM_LOGIN_PREVIEW_PATH`、`GOIM_REGISTER_PREVIEW_PATH` 和 `GOIM_UI_PREVIEW_PATH` 留存本地 Qt 窗口截图，检查 125% 缩放、1240×760 和 900×600 布局，覆盖注册头像、会话与成员搜索、单聊、群聊、好友申请、联系人、群组、设置和离线空状态。
- 本次使用本地示例数据和回环测试服务，未对真实服务、MinIO 或跨节点链路做集成验收。

### 服务端项目介绍与数据库设计

- 重排 [服务端文档](SERVER_DESIGN.md) 并更新 README 入口。先介绍功能、部署和代码分层，第 2 节用表关系图、好友申请和会话样例讲解 10 张表，随后再展开消息事务、Outbox、Kafka 与实时推送。群聊预览的待验证项移至第 8 节。
- 在仓库根目录执行 `python -`，对照 `server/sql/init.sql` 核对 10 张表、图中的 9 个关联和 22 个主键或索引，校验 3 组示例表数据。用 SQLite 内存库对样例消息执行文中的简化统计 SQL，得到 1 条未读。该检查仅验证示例，未执行 MySQL 集成测试。
- 用 `node --input-type=module` 调用 Mermaid 和 jsdom 检查 5 张流程图和 1 张表关系图的语法与结构，2 段 JSON 和 46 处链接及锚点校验通过。模拟尺寸未覆盖各阅读器的实际排版。
- 在 `server/` 执行 `go test -count=1 ./...`、`go vet ./...`、`go build ./...` 均通过，未启用外部服务集成用例。本次只修改 Markdown 文档。

## 注册必须上传有效的个人头像

- 注册 JSON 一次提交头像，Qt 校验并预览，Go 限制体积和尺寸、解码、上传后再创建用户。数据库写入失败时尝试清理新对象。旧账号不强制补传，注册接口需前后端同步升级。
- 在 server 执行 `go test ./...` 通过，覆盖缺图、损坏图片、上传失败、入库失败与 HTTP 注册。使用测试用 S3 接口，未写入真实 Bucket，未启用外部服务集成测试。
- 默认构建目录的可执行文件正在使用，保留原窗口。Windows PowerShell 5 解析构建脚本失败，改用 PowerShell 7 执行 `& .\scripts/build-client.ps1 -BuildDir client\qt\build-avatar`，构建部署和原生 Qt 测试 7/7 通过。已检查注册截图，无头像时只显示选图入口。

## 建群与邀请校验实际操作人的好友关系

- 创建群聊和新增成员在事务内批量检查有效好友，邀请人只可添加自己的好友，现有群员保持幂等。群成员接口补充头像 Key。补充服务层拒绝用例和隔离 MySQL 集成场景。
- 在 server 执行 `go test ./...`、`go vet ./...`、`go build ./...` 均通过。未启用外部服务集成测试，真实 MySQL 下的锁及跨节点行为待联调。

## 服务端数据字典与消息分发说明

- 在[服务端设计](SERVER_DESIGN.md)第 2 节逐表补充字段类型、可空性、默认值、用途、约束与索引列顺序。用好友申请、单聊创建、成员进度和未读统计解释设计。第 5 节保留 Kafka 的分工、乱序与重复推送，删去分区计算和分配示例。
- 在仓库根目录用 `python -X utf8 -` 调用本机 MySQL 8.0.43，以临时数据目录和独立共享内存启动禁用 TCP 的实例。两次执行 `server/sql/init.sql` 后，对照 `information_schema` 核对 10 张表、79 个字段、31 个索引（含 3 个 InnoDB 自动补建索引）、17 个外键和 16 条检查约束，均与文档一致。
- 临时实例多次短连接时遇到共享内存连接错误，改为批量执行示例 SQL 后通过。验证了反向重复申请、拒绝后再次申请、好友 ID 顺序、单聊映射、回执上限（已读不能超过送达）、消息去重、会话序号和 Outbox 唯一约束。示例查得 1 条未读。已清理临时库，未接触业务数据。
- 用 `node --input-type=module` 调用 Mermaid 与 jsdom，4 张流程图、1 张表关系图的语法和 SVG 结构、JSON 示例及 65 处链接与锚点校验通过。未检查各 Markdown 阅读器的实际排版。
- 在 `server/` 首次执行 `go test -count=1 ./...` 时，工作区内群组服务构造函数与调用方参数暂时不一致。两处同步后重新执行该命令及 `go vet ./...`、`go build ./...` 均通过。本次只修改文档，未启用 Go 外部服务集成测试或复测跨节点收发。

## 真实头像与好友建群窗口

- Qt 移除彩色人形占位。导航、会话、消息、联系人、群成员侧栏和选人窗口复用鉴权下载，按账号及头像 Key 缓存。无图时仅显示姓名。登录后仍可在设置更换头像。
- 建群和邀请共用左右双栏，分页加载本人好友，支持本地筛选、鼠标或空格多选、移除和人数限制。排除自己、停用账号、重复和已在群中的好友。成员管理独立展示角色，按权限提供操作。
- 在仓库根目录执行 `cmake --build client/qt/build-avatar -j 4` 和 PowerShell 7 的 `& .\scripts/build-client.ps1 -BuildDir client\qt\build-avatar`，构建部署及 Windows 原生 Qt 测试 7/7 通过。窗口用例使用本机 HTTP 测试服务验证图片下载、缓存去重和版本切换，检查了注册、建群、邀请、群成员管理和聊天侧栏的实际窗口截图。首次筛选测试误选了管理页的搜索框，修正查找范围后通过。
- 在 server 通过 `python -X utf8 -` 启动仅监听本机随机端口的临时 MySQL 8.0.43，执行 `go test -count=1 -v ./internal/repository -run 'TestGroupMembershipRoleAndJoinedSequenceBoundaries|TestAuthServiceWithMySQLRepositories'`，两项通过，临时实例已关闭。对象存储使用隔离测试替身，未连接真实 Bucket 或复测双节点互发。

## 带头像的 Qt 窗口预览

- 窗口测试支持从本机照片目录按测试用户 ID 加载头像，并修正示例会话里重复的好友 ID。建群左右列表、邀请、群管理、联系人和聊天窗口使用一致的照片。正式客户端、用户账号和存储未改动。
- 在仓库根目录执行 `cmake --build client/qt/build-avatar --target goim_client_window_tests -j 4` 成功。指定 `GOIM_UI_AVATAR_DIR` 和 `GOIM_UI_PREVIEW_PATH` 运行 `goim_client_window_tests.exe`，5 项通过，已查看实际窗口截图。使用 [Unsplash](https://unsplash.com/license) 示例照片，仅存于忽略的 runtime 目录。
- 不指定测试照片执行 `ctest --test-dir client/qt/build-avatar --output-on-failure`，7/7 通过。未连接真实服务。

## 通讯录与好友申请分栏

- 左侧第二个入口保留主窗口导航，中栏提供本地搜索、“新的朋友”和可折叠的联系人列表。右栏按选择显示申请、查找添加或好友资料。头像沿用账号图片；接受、拒绝、撤回使用现有接口，收到和发出的申请按方向取对方资料，每页 20 条。删除默认取消，确认后保留原会话历史。发消息会打开对应单聊。
- `cmake --build client/qt/build-avatar -j 4` 构建通过。最初新增的模型函数位置错误，移出匿名命名空间后重新构建。使用测试照片运行 `goim_client_window_tests.exe`，6 项通过，查看了原生 Windows 主窗口申请、添加、详情及 900×600 窄窗截图。修正选中头像偏色和搜索结果上方留白。
- `ctest --test-dir client/qt/build-avatar --output-on-failure` 7/7 通过。通过本机 HTTP 测试服务验证申请方向、接受与撤回、删除确认和取消。未对真实账号执行申请或删除，未复测分布式服务。

### 2026-12-27 · 通讯录待处理申请角标

- 联系人导航与“新的朋友”同步显示收到且待处理的申请总数，超过 99 显示 99+。登录、进入通讯录、手动刷新与每 5 秒查询已有分页接口，接受或拒绝后立即更新并复核。查看、切页和撤回发出的申请不清零，退出后停止轮询并丢弃旧响应。
- 在 PowerShell 执行 `& .\scripts\build-client.ps1 -BuildDir client\qt\build-contacts`，编译部署成功，CTest 7/7 通过。使用本地 HTTP 测试及原生窗口验证跨页数量、接受、拒绝、撤回、退出和两个角标的显示与隐藏，检查了测试窗口截图。
- 远端变更依赖轮询及网络响应，暂未使用真实账号发起申请联调。

### 2026-12-27 · 按授权清空本机开发库

- 新增 `server/sql/clear_local_data.sql`，要求显式指定当前库名，保留表结构、外键和自增序号。仅用于确实需要丢弃所有业务数据的本机开发库。
- 通过临时本地工具 `cd server; go run ../runtime/clear_local_data.go` 核对本机地址、库名、表及账号数量，按脚本顺序执行 10 条 DELETE。提交前和提交后逐表检查均为零行。临时工具不随项目分发。
- 未操作 MinIO、Redis、Kafka 或客户端缓存。旧客户端应退出，使用新头像重新注册。

### 2026-12-27 · 群聊组合头像和搜索结果头像回归

- 会话列表和标题栏使用前四位有头像的成员照片。后台按群串行加载，五分钟内复用成员信息，打开群聊及成员变更后使用最新名单。头像版本变化时更新拼图，切换账号时清除成员与照片映射。没有可用照片时不生成替代头像。
- 搜索行在昵称与用户名相同时只显示一次。用本地 HTTP 测试覆盖搜索响应、鉴权下载、列表显示、群成员预取与缓存、头像变更和账号清理。未改动服务端接口。
- `cmake --build client/qt/build-contacts -j 4` 成功，`ctest --test-dir client/qt/build-contacts --output-on-failure` 7/7 通过。关闭测试照片后单独运行 `goim_client_window_tests.exe` 6/6 通过。检查原生 Qt 窗口预览中搜索结果、双角标和二至四人组合头像。未往真实存储写入照片，未使用真实账号联调。

### 2026-12-27 · 独立群聊列表与资料页

- 第三个导航入口打开群聊目录，按群名搜索已加入的群聊。单击查看群资料和成员，双击或点“发消息”进入聊天。管理入口复用权限校验和成员操作。只有独立的“创建群聊”按钮会进入建群选人流程，创建成功后定位到新群。
- 目录使用现有会话模型和成员接口，切换群聊后忽略其他群的成员响应，退出账号时清理选择和资料。没有修改服务端和协议。
- `cmake --build client/qt/build-contacts -j 4` 成功。初次预览路径缺少扩展名，修正后发现旧测试会找到隐藏的群聊搜索框，已将定位范围限定到消息栏。用测试照片运行 `goim_client_window_tests.exe` 7/7 通过，检查了 1060×680 和 900×600 两种窗口截图及选中色。执行 `ctest --test-dir client/qt/build-contacts --output-on-failure` 7/7 通过。
- 验证覆盖空列表、过滤单聊、群名搜索、成员加载重试、创建后选中、切换及移除群聊、管理入口、聊天跳转和退出清理。未在真实库创建群聊。

### 2026-12-27 · 导航未读角标、发送键与设置资料

- 消息入口显示所有会话未读总数，已读、移除会话或退出后同步更新。好友申请每 2 秒复核，恢复前台和 WebSocket 就绪时主动查询。会话选中背景贴边，圆角 2 px。
- 固定 Enter 发送、Shift+Enter 换行，用输入法预编辑事件保护中文候选操作。去掉快捷键选项和常驻提示。设置页显示本人真实头像，资料页隐藏用户及群 ID。
- `cmake --build client/qt/build-contacts -j 4`、`goim_client_window_tests.exe` 和 `ctest --test-dir client/qt/build-contacts --output-on-failure` 通过，CTest 7/7。检查原生窗口测试截图和模拟请求，未用真实账号互发验证。

### 2026-12-27 · 可选群头像服务端接口

- 建群接口接受可选 Base64 头像，按现有图片限制校验并写入 MinIO。新群写入已有头像字段，数据库事务失败则尝试删除新对象。只允许当前成员通过群头像接口读取。未提供图片时仍支持客户端拼图。
- 在 server 运行 `gofmt`、`go build -o bin/goim.exe .`、`go test ./...` 及 `go test ./internal/service -run TestGroup -v` 均成功。测试使用对象存储替身，覆盖非法图片、回滚清理、成员及非成员读取。未对真实 MinIO 执行写入，未做真实双节点联调。
- 接口说明已更新至 docs/API.md。使用自定义头像前需更新运行中的服务端，无需改表。

### 2026-12-27 · 两步建群与自定义群头像显示

- 先勾选好友，再弹出群名称和可选群头像窗口。返回不丢已选好友。注册和建群复用图片校验与预览，上传预览时读取的同一份图片。群聊资料、会话列表和聊天标题共用按账号、群和版本隔离的头像缓存，未设置时保留成员拼图。
- `cmake --build client/qt/build-contacts -j 4` 成功。首次测试发现旧断言检查了输入框自身的隐藏标记，改为验证整个弹窗及输入框在邀请时均不可见。运行 `goim_client_window_tests.exe` 8/8 和 `ctest --test-dir client/qt/build-contacts --output-on-failure` 7/7 通过，检查选人、群资料弹窗、角标、设置等 Qt 原生预览。
- 本地 HTTP 测试验证创建请求内容、头像获取和缓存、重新同步、旧版本响应忽略及好友申请定时刷新。未向真实服务建群。现有 8080 进程早于新版本，未中断，使用自定义群头像前需要重启到新服务端。

### 2026-12-27 · IM-Go 客户端名称与任务栏图标

- Windows 可执行文件改名为 `IM-Go.exe`，嵌入 16–256 px 共十档图标和版本信息。Qt 窗口、登录注册页及命令行提示使用 IM-Go。保留旧版应用与组织内部标识、设备 ID 和缓存路径，兼容既有设置和本地数据库。
- 修正 MinGW 工具路径含空格时的资源编译问题。部署脚本识别新程序名，相同内容的运行库不重复覆盖，避免旧客户端占用文件导致部署失败。
- `cmake --build client/qt/build-contacts -j 4` 和 `& .\scripts\build-client.ps1 -BuildDir client\qt\build-contacts` 成功，CTest 7/7 通过。检查了登录注册窗口截图、窗口图标和标题，使用 `objdump -x`、文件版本属性与 `System.Drawing.Icon.ExtractAssociatedIcon` 核对十档图标、程序名称及 Windows 提取的图像。
- 未关闭原有客户端，未改动已固定的任务栏快捷方式。通过新文件启动新版，旧快捷方式如有需要可重新固定。
