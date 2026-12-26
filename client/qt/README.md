# IM-Go Qt 桌面客户端

本目录是独立 CMake 工程，使用 Qt 6.8+、C++17、Widgets、Svg、Network、WebSockets、SQL（SQLite）、Concurrent 与 Qt Test。它与 `server/` 的 Go 模块和构建流程完全独立。

## 当前实现

- 注册必须从本机选择个人头像，可预览、更换或移除。支持 PNG、JPEG、GIF，安装 Qt WebP 插件时还支持 WebP。原图最大 5 MiB、单边不超过 12000 像素、总计不超过 4000 万像素。点击“创建账号”时一次提交注册资料和头像，需使用新版服务端并配置好 MinIO。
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
- 会话摘要接入会话列表；选择真实会话后加载本地历史并可编辑、发送与重试消息。
- 消息界面（2026-12-26 完善）：`MessageModel` 按十进制 seq 数值排序、按 client_msg_id 合并 pending/accepted/push；自绘聊天气泡区分左右、时间与“发送中/已发送/已送达/发送失败”，长文本自动换行，失败气泡可点击重试。
- 聊天主窗口支持 Ctrl+K 聚焦会话搜索，点击“+”从联系人发起聊天，编辑区提供独立的文件和图片按钮。群聊加载成员昵称与人数，点击“群成员”可在右侧搜索成员、进入管理窗口，按 Esc 收起。窄窗时侧栏覆盖部分聊天区，点回输入区可收起。
- 会话列表使用自绘 Delegate 显示头像、名称、最后消息、时间与未读角标；发送或收到消息立即更新摘要。
- 左侧第二个入口打开通讯录。中间栏可用 Ctrl+K 搜索联系人，按昵称或用户名筛选。“新的朋友”在右侧按收到和发出分页显示好友申请，支持查找用户、填写验证信息、接受、拒绝与撤回。选择联系人查看头像、昵称、用户名、用户 ID 和注册时间，可直接发消息或确认删除好友。删除好友保留历史会话。
- 左侧“发起群聊”只展示当前账号的有效好友，可按昵称或用户名过滤，勾选后在右侧核对和移除。已有群聊从“群成员 → 管理群成员”进入，群主及管理员可以邀请尚未在群内的好友。
- 附件：编辑器提供附件按钮与上传进度；图片/文件在 WS 发送前先 HTTP multipart 上传并绑定，消息气泡显示下载/打开按钮，下载走鉴权代理和 `QSaveFile`，完成后可调用系统默认程序打开。
- 会话可靠性：支持 pending 重连后同 UUID 重发、永久失败状态、输入框 Enter 发送 / Shift+Enter 换行、WS 认证失效后 Refresh 轮换并重新握手。
- SQLite 连续游标保持数值语义；摘要、乱序推送和 accepted 均不会用较小 seq 覆盖较大的 `last_seq`。
- 界面优化（UI-01 至 UI-06）：统一附件卡片布局、会话搜索与线性导航图标、消息头像和时间分隔、草稿与滚动锚点、真实 delivered/read 回执、每文件独立上传/下载进度与取消、有限传输队列、后台缩略图/预览、群成员搜索与角色化确认、发送/接收提示音设置。完整阶段与限制见 `docs/PROGRESS.md`。
- Qt Test 的 7 组测试覆盖注册和头像、协议与文件名、模型、自绘列表、窗口交互、缩略图和 SQLite 迁移。

运行 `goim_client_window_tests` 时，设置 `GOIM_UI_PREVIEW_PATH` 为主窗口截图的完整 PNG 路径，其他窗口的截图会追加相应后缀。可选的 `GOIM_UI_AVATAR_DIR` 指向本地测试照片目录，按测试用户 ID 放入 `1.jpg` 至 `5.jpg`。窗口测试不上传照片，正式客户端不读取该目录。

## 浅蓝主题与资源

客户端采用固定浅色外观，原生 Qt Widgets 保留现有窗口与消息模型。颜色由 `src/ui/Theme.h` 和 `Theme.cpp` 集中设置，`resources/theme.qss` 控制间距、边框和交互状态。会话列表和消息气泡使用同一套颜色。聊天、联系人、群成员与选人窗口只显示用户上传的头像，按账号和头像 Key 缓存。未设置头像的旧账号只显示名称，可以在设置中补传。

导航、群成员按钮和编辑区使用 [Microsoft Fluent System Icons](https://github.com/microsoft/fluentui-system-icons) 的 14 个 SVG，来自 `@fluentui/svg-icons` 1.1.348。[MIT 许可文件](resources/fluent/LICENSE) 随图标一起编入资源。构建需要 Qt SVG 开发模块，Windows 部署时需保留 `Qt6Svg.dll`。无需安装 npm、Codex 技能或 FluentQt 控件库即可构建。

## 构建

在当前 Windows 环境中，从仓库根目录执行 `./scripts/build-client.ps1` 可完成编译、部署运行库与测试。默认启动文件为 `client/qt/build-qt6/IM-Go.exe`。下方为自选构建目录的 CMake 示例。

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
.\client\qt\build\IM-Go.exe --server http://127.0.0.1:8080
```

## Windows x64 安装包

在已配置的开发机上双击 [package-windows.cmd](../../scripts/package-windows.cmd)，按提示输入服务器根地址。

- **填入地址并回车**，生成预设地址的安装包。首次安装跳过地址页，用户可直接登录。地址会写入安装包，收到安装包的人可以查看。请勿填写账号、密码或令牌。
- **直接回车**，生成通用安装包，用户安装时填写地址。

命令行打包可用 `-ServerUrl` 指定地址。例如从仓库根目录运行以下命令，将示例地址换成实际地址。

```powershell
.\scripts\package-windows.cmd -ServerUrl "https://im.example.com"
```

脚本构建 Release、执行 Qt 测试、收集运行库与许可文件，再调用 [Inno Setup 脚本](installer/IM-Go.iss)。成功后从 `runtime\releases` 取出 `IM-Go-Setup-<版本>-x64.exe` 与同名 `.sha256`。版本号来自本工程 `CMakeLists.txt` 中的 `project(... VERSION ...)`。同一版本的不同服务器安装包会使用相同文件名，请在再次打包前另存需要保留的产物。

构建机需要 CMake、MSYS2 MinGW64 的 GCC、Make、binutils、Qt 6.8 以上（含 Test、SVG、WebSockets、SQLite 插件）及带简体中文语言文件的 [Inno Setup 7](https://jrsoftware.org/isdl.php)。脚本优先查找本机 `runtime\tools\InnoSetup\ISCC.exe`，也可指定本机工具路径。

```powershell
.\scripts\package-windows.cmd -QtRoot "C:\msys64\mingw64" -Iscc "C:\Program Files\Inno Setup 7\ISCC.exe"
```

- 安装包只包含桌面客户端及其运行依赖。Go 服务端须单独运行。安装和升级前请退出正在使用该安装目录的客户端。
- 默认安装到当前用户的 `%LOCALAPPDATA%\Programs\IM-Go`。地址可包含端口和路径前缀，无需追加 `/ws`。仅在服务端和客户端位于同一台电脑时使用 `http://127.0.0.1:8080`。安装时优先采用 `/SERVER` 参数，其次沿用安装目录的原地址，最后使用打包时的预设值。无交互安装可传入 `/VERYSILENT /NORESTART /SERVER=https://im.example.com`。
- 登录页点“服务器设置”，填写地址并保存。切换地址会重启客户端，其他已打开的客户端需自行重启。启动时优先使用本次命令行 `--server`，其次读取程序旁的 `server.ini` 中 `[network]` 下的 `server`，缺省使用本机地址。覆盖安装时默认沿用原地址。
- 服务器地址不同会使用独立的本机设置与聊天缓存。默认地址保留原有数据目录。以前通过 `--server` 连接其他地址的旧缓存不会自动迁移。卸载保留地址文件与用户数据。
- 脚本只在本地构建，无上传步骤。安装包、校验文件、工具目录和本机地址配置由 Git 忽略。当前产物没有代码签名。

## 当前验证结果

2026-12-26 已通过 MSYS2 安装 Qt 6.10.0 与 Qt Creator。使用 MSYS2 GCC 15.2.0、MinGW Makefiles 配置 `client/qt/build-qt6`，新增客户端源码编译、链接成功；部署 Qt 与 MinGW 运行库后，`ctest` 3/3 通过（协议、消息模型、SQLite 游标/去重/缺口）。

实际窗口验收：使用真实 Go 服务端完成注册、登录、主窗口、会话摘要同步、会话选择、消息输入与 Enter 发送，消息气泡显示“已发送”；联系人窗口搜索到真实用户；群组创建/成员管理窗口可正常打开。测试期间未操作或关闭项目所有者已经登录的旧客户端窗口。
