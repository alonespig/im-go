# GoIM Qt 桌面客户端

本目录是独立 CMake 工程，目标技术栈为 Qt 6、C++17、Widgets、Network、WebSockets、SQL（SQLite）与 Qt Test。

客户端的登录注册、主界面、SQLite 缓存、WebSocket、`SyncManager` 四种同步触发、消息状态、群组和附件功能将在对应里程碑逐步实现。当前环境未在 PATH 中找到 Qt 6 工具链；真实构建与界面交互结果只记录到 `docs/PROGRESS.md`，不会以静态界面冒充验收。
