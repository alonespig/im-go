# GoIM — 分布式即时通信系统

GoIM 是一个采用模块化单体部署的 Go 分布式 IM 服务端，以及使用 Qt 6 / C++17 构建的桌面客户端。仓库采用单仓库、多端独立开发的 Monorepo 结构。

- [GoIM 服务端入门](docs/SERVER_GUIDE.md) 从一条跨节点消息讲起，结合示例数据、流程图和练习，学习 MySQL 表设计、Redis 路由、Kafka 分发和 MinIO 文件存储。
- [GoIM 服务端架构与数据库设计](docs/SERVER_DESIGN.md) 介绍项目功能、10 张业务表的关系，以及消息从入库到跨节点推送的过程。
- [HTTP 与 WebSocket 接口](docs/API.md) 包含请求参数、响应格式、实时事件及错误码。
- 长期开发约定：[AGENTS.md](AGENTS.md)
- 实现规格：[DEVELOPMENT_SPEC.md](DEVELOPMENT_SPEC.md)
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
docs/              接口协议、服务端设计与入门教程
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

详见 [Qt 客户端构建与服务器设置](client/qt/README.md)。

## 当前状态

服务端已实现 M0–M7 功能，Qt 客户端支持好友与群聊、消息回执、断线补拉、附件传输与预览。参见[测试覆盖范围](docs/SERVER_DESIGN.md#测试覆盖范围)和[双节点部署说明](deploy/README.md)。性能压测及两个桌面客户端连接真实 MinIO 的文件收发验收仍待完成。
