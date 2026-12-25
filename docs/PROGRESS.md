# GoIM 开发进度记录

本文件按里程碑记录完成项、实际执行的命令与结果、剩余事项与限制、构建环境以及提交说明。只记录真实执行过的测试与观察到的结果；未运行或缺少外部环境的验收项明确标注为未验证。

## 构建环境（本机）

| 组件 | 状态 | 位置 / 说明 |
| --- | --- | --- |
| Go | 可用 | `go1.26.7 windows/amd64`，位于 `E:\Compile environment\go`（路径含空格），`GOPROXY=https://goproxy.cn,direct` |
| GCC (cgo) | 可用（需变通） | MSYS2 GCC 15.2.0，位于 `E:\Compile environment\msys64\mingw64\bin`（路径含空格） |
| Git | 可用 | 2.47.1 |
| CMake | 可用 | 4.0.1 |
| Qt 6 | **缺失** | 本机仅发现 Qt 5.14.2（`D:\Workspaces\Qt5.14.2`）。规格固定使用 Qt 6，不降级使用 Qt 5；Qt 客户端构建与运行验收在找到/安装 Qt 6 前受阻 |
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
