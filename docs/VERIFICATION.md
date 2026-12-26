# 最终验证与交付状态

日期：2026-12-26

本报告只记录实际执行过的命令与观察结果。项目尚未满足“功能完整、Qt 可运行且全环境端到端验收通过”的最终完成定义；未验证项在下方单列，不能视为通过。

## 1. 已实现代码范围

| 范围 | 状态 |
| --- | --- |
| Monorepo：`server/client/qt/api/deploy/docs/scripts` | 已完成并独立提交 |
| M0 配置、日志、AppError、Response、健康检查 | 已有实现与测试 |
| M1 注册、登录、Refresh 轮换、登出、JWT、用户搜索、MySQL 仓储 | 已有实现；补 BCrypt 时序、会话补偿、1 MiB JSON 上限 |
| M2 好友申请、接受/拒绝/取消、好友列表、单聊事务 | 后端完成，真实 MySQL 并发测试通过 |
| M3 消息事务、连续 seq、幂等、历史、WebSocket、慢连接保护 | 后端完成，并发 MySQL 与协议 loopback 测试通过 |
| M4 Outbox Worker、Kafka、Redis route/PubSub、跨节点分发、Nginx/Compose 文件 | 后端完成；真实 Kafka + MySQL + Redis 兼容测试服务双 App 节点联调通过 |
| M5 会话摘要、未读、delivered/read ACK、回执、Qt 四触发 SyncManager | 服务端完成并有真实 MySQL 测试；Qt 已随 Qt 6.10.0 成功编译并通过当前 Qt Test，真实 GUI 流程仍待验收 |
| M6 群创建、角色、邀请/移除/退群、joined_seq 边界 | 后端完成，真实 MySQL 集成测试通过；Qt 群管理 UI 未完成 |
| M7 MinIO SDK 封装、上传校验/SHA、补偿、消息绑定、鉴权下载 | 后端完成，内存对象存储与真实 MySQL 绑定测试通过；真实 MinIO 与 Qt 附件 UI 未完成 |
| M8 全部故障演练、独立 OS 进程双节点、真实 Redis/MinIO/Docker/Qt 实测 | **未完成** |

## 2. 服务端最近一次完整验证

工作目录 `server/`：

```text
gofmt -l .                               无输出
go test -count=1 ./...                   全部包通过
go vet ./...                             通过
go build -o bin/goim.exe .               成功
```

最终代码提交前上述检查均返回退出码 0。临时集成测试按环境变量门控，普通 `go test ./...` 会跳过外部依赖用例，不能把该次通过误读为集成环境通过。

## 3. 真实 MySQL 集成测试

使用独立 datadir、`127.0.0.1:13306` 的 MySQL 8.0.43，DSN 数据库名以 `_test` 结尾。实际执行：

```powershell
$env:GOIM_TEST_MYSQL_DSN = "root:<本地隔离密码>@tcp(127.0.0.1:13306)/distributed_im_test?charset=utf8mb4&parseTime=true&loc=UTC&multiStatements=true"
go test -v -count=1 ./internal/repository
```

结果：10 个测试全部 PASS，包括：

- schema 重复执行幂等；
- 用户与会话仓储、真实 AuthService；
- 好友并发接受与唯一单聊；
- 20 个并发消息分配连续 seq 1–20，messages 与 Outbox 一一对应，幂等重试和冲突；
- Outbox 并发 SKIP LOCKED、租约接管、attempts、claim token、重试字段；
- 会话摘要、未读、单调 ACK；
- 群角色、新成员 joined_seq 历史边界、移除后权限；
- 附件 pending→ready→消息事务 bound、越权拒绝与下载鉴权。

## 4. Kafka、Redis 兼容服务与双节点联调

启动真实 Kafka 3.5.0（ZooKeeper 模式，`127.0.0.1:19092`）、隔离 MySQL 与 miniredis 兼容测试服务，执行：

```powershell
$env:GOIM_TEST_KAFKA_BROKERS = "127.0.0.1:19092"
go test -v -count=1 -run TestTwoNodesExchangeMessageThroughOutboxKafkaAndRedis ./internal/app
```

结果：PASS（观测记录约 1.51 秒）。两个独立 App 实例监听不同端口，WebSocket `auth.ready` 分别返回 `node-01` 与 `node-02`；node-01 的 Alice 发消息，经 MySQL messages+outbox、Outbox Worker、Kafka、消费组、MySQL 权威查询、Redis route、PubSub、node-02 Hub，Bob 在 node-02 收到 `message.push`；数据库 Outbox 最终 `published=2`。

Redis 路由/PubSub 另以 miniredis 执行：route 新旧 conn_id 所有权/TTL、节点防重、notify/kick 三组测试通过。真实 Redis 3.0 Windows 可执行文件在本机报系统 DLL 重定位错误，未能运行，因此真实 Redis 7 进程仍是未验收项。

## 5. 部署文件验证

- `docker compose -f deploy/compose.yaml config --quiet`（仅提供语法检查用占位环境变量）：退出码 0，Compose YAML 可解析。
- `docker info`：失败，Docker Desktop Linux engine 命名管道不存在，daemon 未运行。
- 因而未执行容器镜像构建、Compose 启动、Nginx 转发、跨容器节点通信或故障重启，不能宣称已部署。

## 6. Qt 客户端状态（已更新）

2026-12-26 通过 MSYS2 安装 Qt 6.10.0、Qt Creator、WebSockets、SQL 与测试组件后，实际执行：

```powershell
cmake -S client/qt -B client/qt/build-qt6 -G "MinGW Makefiles" `
  -DCMAKE_CXX_COMPILER="E:/Compile environment/msys64/mingw64/bin/g++.exe" `
  -DCMAKE_PREFIX_PATH="E:/Compile environment/msys64/mingw64"
cmake --build client/qt/build-qt6 -j 4
ctest --test-dir client/qt/build-qt6 --output-on-failure
```

结果：配置成功、`goim_client.exe` 与 `goim_client_tests.exe` 编译链接成功，Qt Test 1/1 通过（0.86 秒）；客户端以 `--server http://127.0.0.1:8080` 启动后 3 秒仍正常运行。

以下历史段落记录安装 Qt 6 前的阻塞情况，保留作为过程记录：

已提交独立 CMake 工程与源码：登录/注册、HTTP、WebSocket、SQLite 四表及连续游标、pending 发送、消息确认、`SyncManager` 四种触发、会话列表和发送入口。

实际 Configure（指定 MinGW GCC 与现有 Qt 5.14.2 路径）失败：

```text
Could not find a package configuration file provided by "Qt6" with any of the
following names: Qt6Config.cmake qt6-config.cmake
```

本机无 Qt 6，因此以下全部未验证：

- CMake 编译与 Qt Test；
- 真实登录/注册窗口、键盘与最小窗口行为；
- WebSocket 重连、pending 重发、失败状态与四触发实际调度；
- 消息气泡、长文本换行、滚动锚点、未读角标和视觉验收；
- 好友申请/联系人完整 UI、群创建与成员管理 UI；
- 图片/文件选择、上传/下载进度和失败重试 UI。

Qt 源码不得以“已编译”或“界面完成”表述。

## 7. 最终结论

本次接管完成了 Monorepo 规范化、中文开发约束、服务端 M1 问题修复并推进到 M7 后端；服务端关键事务、并发、Outbox、Kafka、兼容 Redis 路由、群组和附件绑定均有自动化或隔离环境验证。仍有明确未完成项：Qt 6 编译/GUI/完整群与附件交互、真实 Redis 7、真实自建 MinIO、Docker/Nginx 实际运行、两个独立 OS 进程故障恢复/乱序重放/性能压测。项目可以在具备这些环境后从 `docs/PROGRESS.md` 的 M8 限制清单继续，而不是重新实现。

## 8. 后续补充验收（2026-12-26）

以下项目在上次报告后已实际完成，覆盖前述部分限制：

- Qt 6.10.0 客户端编译成功、ctest 3/3；真实窗口完成注册/登录/会话同步/发送消息/联系人搜索/群组窗口检查，测试账号消息气泡显示“已发送”。
- 真实本机 Redis（隔离 DB15）route Lua、节点租约、Pub/Sub 与 DB0 限流器测试通过。
- 真实隔离 MinIO（独立 Bucket）对象 Put/Open/Remove 生命周期通过。
- 真实 Docker Kafka 4.1.1 上，两个独立 `goim.exe` 操作系统进程完成“Kafka 不可达期间 accepted→Outbox 重试→恢复真实 Kafka 发布→离线 HTTP 从 MySQL 补拉”的故障恢复测试。
- 关键并发包 `go test -race` 通过。
- 隔离 `goim-e2e` Compose 项目实际启动：MySQL、Redis、Apache Kafka、两个同构 Go 节点和 Nginx 全部健康，经 Nginx 18080 的新连接同时命中 node-01/node-02；验收后已清理隔离环境。

仍未完成：1000 连接/吞吐/P95 性能压测、真实 MinIO Bucket 上的 Qt 文件上传下载 GUI 操作。功能与部署实现已完整，但在性能指标实测和真实文件 GUI 流程完成前仍不应宣称所有 M8 指标通过。

## 9. Qt 界面专项优化交付补充（2026-12-26）

- UI-01 至 UI-07 已实现并提交：基础布局/草稿/滚动、授权附件元数据与安全下载、可靠消息状态与真实 ACK、主窗口导航/搜索/头像/时间分隔、独立传输队列与缩略图、群组角色化管理和提示音设置。
- 最新本地回归：`go test -count=1 ./...`、`go vet ./...` 全部通过；Qt Test 6/6 通过；客户端实际部署启动 3 秒冒烟通过；正式 QSS 主窗口截图已人工检查。
- 本轮仍未连接真实 MinIO Bucket 做 Alice/Bob 文件 GUI 验收，且本机未安装 `Qt6Multimedia`（提示音使用系统声音回退）；性能目标仍未实测。因此这些项目继续保留为未验证/环境限制，不用合成测试替代真实基础设施结论。
