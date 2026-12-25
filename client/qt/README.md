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

## 当前验证限制

本机只有 Qt 5.14.2，没有 `Qt6Config.cmake` 或 Qt 6 工具链。实际执行 CMake Configure 在选择 MinGW 编译器后明确失败于 `find_package(Qt6 REQUIRED ...)`；M3 新增代码也尚未完成编译、ctest 或真实界面交互验收，不能标记为已验证。安装 Qt 6 后应按上述命令重建并检查登录、注册、主窗、WebSocket、SQLite 游标和最小尺寸。
