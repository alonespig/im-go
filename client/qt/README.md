# GoIM Qt 桌面客户端

本目录是独立 CMake 工程，固定使用 Qt 6、C++17、Widgets、Network、WebSockets、SQL（SQLite）与 Qt Test。它与 `server/` 的 Go 模块和构建流程完全独立。

## 当前实现（M2 客户端外壳）

- 登录/注册窗口：用户名、密码、昵称、确认密码、忙碌态与错误提示；调用真实 `/api/v1/auth/login`、`/api/v1/auth/register`，不含静态假数据。
- 异步 HTTP：`QNetworkAccessManager`，统一解析 `Result<T>` 与错误消息，15 秒传输超时。
- 会话状态：access/refresh token 只保存在当前进程内存，不写入 SQLite；退出时调用登出并清空。
- SQLite：每个账号独立数据库文件，初始化 `local_conversations`、`local_messages`、`sync_cursor`、`pending_send` 及约束，为 M5 同步打基础。
- 主窗口：左侧导航、会话列、聊天区、空状态、状态栏与消息编辑区；当前没有真实会话数据时明确显示空状态。
- 协议与测试：提供十进制 ID 校验、序号比较、统一响应包络解析及 Qt Test 用例。
- WebSocket（M3）：带 Bearer Header 握手，处理 `auth.ready`、`message.send`、`message.accepted`、`message.push` 与 `error`；断线按 1/2/4/8/16/30 秒上限加随机抖动重连。
- 本地消息（M3）：发送前在单个 SQLite 事务写入 `local_messages(pending)` 与 `pending_send`，收到 accepted 后绑定权威 ID/seq 并移除待发；收到的推送按 `message_id` 与 `(sender_id, client_msg_id)` 去重，只有 SQLite 提交后才在事务内推进连续 `sync_cursor`。
- `ChatController` 只在本地持久化成功后发送；服务端拒绝时标记失败，可重试标志随信号交给后续 UI/重发逻辑。
- `SyncManager`（M5）：统一处理登录、WebSocket 重连、实时 seq 缺口与 30 秒周期对账四个触发；全局最多并行同步 3 个会话，同一会话 in-flight 时只置 dirty，不重复发请求；每次异步回调校验账号代次，退出或切换账号后的旧响应不会写入新缓存。
- 同步先拉全量会话摘要并保存权威未读/游标，再从本地 `last_contiguous_seq` 按 100 条分页补拉；历史不重复增加未读，每条消息提交 SQLite 后才在事务内推进连续游标，完成后发送 `message.delivered`。
- 会话摘要接入会话列表；选择真实会话后可编辑并发送消息。消息气泡、失败重试按钮和完整历史渲染仍待 Qt 6 环境与后续 UI 提交。

## 构建

```powershell
cmake -S client/qt -B client/qt/build -G "MinGW Makefiles" `
  -DCMAKE_C_COMPILER="<GNU gcc>" `
  -DCMAKE_CXX_COMPILER="<GNU g++>" `
  -DCMAKE_PREFIX_PATH="<Qt 6 安装前缀>"
cmake --build client/qt/build
ctest --test-dir client/qt/build --output-on-failure
```

运行：

```powershell
.\client\qt\build\goim_client.exe --server http://127.0.0.1:8080
```

## 当前验证结果

2026-12-26 已通过 MSYS2 安装 Qt 6.10.0 与 Qt Creator。使用 MSYS2 GCC 15.2.0、MinGW Makefiles 配置 `client/qt/build-qt6` 成功；`goim_client.exe` 与 `goim_client_tests.exe` 均成功链接，`ctest` 1/1 通过，客户端完成 3 秒启动冒烟且进程保持运行。

已验证范围是 CMake 配置、C++/Qt 编译、协议 Qt Test 和启动冒烟；登录/注册/主窗的真实鼠标键盘交互、最小尺寸和视觉截图验收仍待继续。
