# GoIM — 分布式即时通信系统

GoIM 是一个采用模块化单体部署的 Go 分布式 IM 服务端，以及使用 Qt 6 / C++17 构建的桌面客户端。仓库采用单仓库、多端独立开发的 Monorepo 结构。

- [GoIM 服务端入门](docs/SERVER_GUIDE.md) 从一条跨节点消息讲起，结合示例数据、流程图和练习，学习 MySQL 表设计、Redis 路由、Kafka 分发和 MinIO 文件存储。
- [GoIM 服务端架构与数据库设计](docs/SERVER_DESIGN.md) 介绍项目功能、10 张业务表的关系，以及消息从入库到跨节点推送的过程。
- 长期开发约定：[AGENTS.md](AGENTS.md)
- 实现规格：[DEVELOPMENT_SPEC.md](DEVELOPMENT_SPEC.md)
- 接管审查：[docs/AUDIT.md](docs/AUDIT.md)
- 最终验证与未完成项：[docs/VERIFICATION.md](docs/VERIFICATION.md)
- 阶段进度与实测记录：[docs/PROGRESS.md](docs/PROGRESS.md)
- 共享 HTTP/WebSocket 契约：[api/README.md](api/README.md)

## 目录

```text
server/            独立 Go 模块：服务端、测试、SQL 与本地配置
  cmd/             Cobra 入口（仅 root、server）
  internal/        API、业务、仓储、IM、Worker 与基础设施
  pkg/             配置、日志、错误、JWT 等公共代码
  sql/init.sql     MySQL 8.0 初始化脚本
  config.yaml      本地唯一配置（Git 忽略，不入库）
client/qt/         独立 CMake 工程的 Qt 6/C++17 客户端
api/               前后端共享协议与示例
deploy/            Docker Compose、镜像与 Nginx 配置
docs/              审查、进度、协议和部署说明
scripts/           可重复执行的构建与测试脚本
```

## 服务端构建

依赖 Go 1.26+、MySQL 8.0+、Redis。Kafka、MinIO 为分布式消息与附件里程碑所需依赖。所有命令在 `server/` 下执行：

```powershell
Set-Location server
Copy-Item config.example.yaml config.yaml   # 首次使用时填写本地凭据
go mod download
go test ./...
go vet ./...
go build -o bin/goim.exe .
.\bin\goim.exe server
```

也可以使用仓库脚本：

```powershell
.\scripts\test-server.ps1
.\scripts\build-server.ps1
```

服务只读取 `server/config.yaml`，不读取其他环境配置文件，也不通过环境变量组装配置。配置模板见 [`server/config.example.yaml`](server/config.example.yaml)，其中的占位值不能用于实际部署。`config.yaml` 已被 `.gitignore` 忽略，禁止提交真实密码、JWT 密钥或 MinIO 密钥。

## 客户端构建

客户端要求 Qt 6（Widgets、Network、WebSockets、SQL、Test）与支持 C++17 的编译器：

```powershell
cmake -S client/qt -B client/qt/build -DCMAKE_PREFIX_PATH="<Qt 6 安装前缀>"
cmake --build client/qt/build --config Debug
ctest --test-dir client/qt/build -C Debug --output-on-failure
```

当前机器的 Qt 安装与客户端可构建状态以 `docs/PROGRESS.md` 的最新实测记录为准。

## 当前状态

服务端 M0–M7 功能、Qt 6.10.0 客户端、真实 Redis/MinIO/Docker Kafka 自动验收、独立 OS 进程 Outbox 故障恢复及隔离 Compose+Nginx 实际部署均已实现并通过对应测试。Qt 客户端已完成 UI-01 至 UI-06：附件授权元数据与安全下载、消息可靠状态、主窗口导航/搜索/视觉层级、独立传输队列与图片缩略图、群组角色可见性、设置及提示音回退，并通过 6 组 Qt Test 和实际主窗口截图检查。当前剩余主要是性能压测与真实 MinIO Bucket 上的 Alice/Bob 文件 GUI 实测，准确范围、命令与限制见 [`docs/PROGRESS.md`](docs/PROGRESS.md) 与 [`docs/VERIFICATION.md`](docs/VERIFICATION.md)，接口见 [`docs/API.md`](docs/API.md)。
