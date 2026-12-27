# AGENTS.md — Go 分布式即时通信系统

> 本文件是项目仓库根目录的长期开发约定。先完整阅读同目录的 `DEVELOPMENT_SPEC.md`，再修改代码。两份文件是本项目当前实现依据；之前的 V1.0 Word 设计稿仅作背景参考，若存在差异以本次规格为准。2026-12-26 接管后，仓库采用单仓库、多端独立开发的 Monorepo 结构；与原规格根目录布局冲突之处，以本文件第 6 节为准。

## 1. 项目边界

- 开发一个可运行、可测试、可部署的 Go 分布式 IM 系统，以及 Qt 6/C++17 桌面客户端。
- 服务端是模块化单体，运行同一个 Go 程序的多个实例；不拆微服务，不引入 gRPC、etcd、RocketMQ、RabbitMQ 或另一套消息队列。Kafka 是异步消息队列，Redis 是路由、在线状态、缓存与 Pub/Sub 节点通知，MySQL 是业务和消息的权威存储。
- 文件存储使用用户自建 MinIO。缺少实际地址/密钥时使用占位配置和独立测试环境，不替换为其他云服务，不向用户真实 Bucket 写入测试文件，除非已获授权。
- 使用 Cobra、Gin、Gorilla WebSocket、GORM、go-redis、kafka-go、Viper、Zap、JWT、MinIO Go SDK。使用 Qt Widgets、Qt Network、Qt WebSockets、Qt SQL、CMake；不擅自更换技术栈。
- 服务端仅加载 `server/config.yaml`，通过 Viper 反序列化强类型 Config；不要生成 `config.dev.yaml`/`config.prod.yaml`，也不要另建 env 配置体系。只用 `server.mode` 设置 Gin 模式。真实凭据允许放入本地配置文件，但必须忽略该文件，不提交真实密钥或聊天数据。
- `server/cmd` 仅先实现 root 与 server 命令。数据库由 `server/sql/init.sql` 初始化，暂不加 migrate/version 命令。

## 2. 工程约定

- 遵守规格定义的目录。API 层放 `handler`、`response`、`middleware`、`router`、`dto`、`mapper`。Mapper 转换业务对象与 DTO；Response 负责泛型 `Result[T]`、HTTP 状态与统一输出。Handler 禁止直接访问数据库或 Kafka。
- 业务错误使用 `pkg/errcode.AppError`，支持 `New`、`Wrap`、`Unwrap`、`Is`；错误链可通过标准库 `errors.Is/As` 检查。`Wrap` 返回新对象，不能修改全局预定义错误。未知错误对外返回通用错误，底层原因仅进入安全的内部日志。
- 日志统一经 `pkg/logger` 初始化/封装的 Zap 记录；禁止每个模块自行创建 Logger、散落 `fmt.Println`、打印完整 token、密码、密钥或聊天正文。记录 `request_id`、`node_id`、`conversation_id`、`message_id`、`event_id` 等必要定位字段；避免同一失败被逐层反复记录。
- Service 管业务规则和事务；Repository 封装数据访问；IM 管连接、心跳及路由；Worker 管 Outbox/Kafka 异步任务；App 做依赖装配、启动、停止。避免循环依赖、空壳抽象和过度封装。
- Go 代码使用 `gofmt`；所有 I/O 设置 context、超时和可控退出；不得用无限 goroutine、无限 channel、永不停止的定时器。Qt 只在 GUI 线程操作 UI，网络使用异步信号槽，数据库连接只用于所属线程。
- 数据库 ID 和会话 seq 在网络 JSON 中始终用十进制字符串；消息去重以 `sender_id + client_msg_id`，排序以会话 seq。新增接口和数据结构时同步更新文档及测试。
- 项目自行编写的代码注释统一使用简体中文。导出的包、接口、结构体、函数及方法按需编写中文文档注释；Go 导出标识符的文档注释以标识符名称开头。保留英文技术术语和代码标识符。
- Repository 对外接口统一放在 Repository 层，使用 `UserRepository`、`SessionRepository` 等导出名称；具体实现使用 `userRepository`、`sessionRepository` 等包内私有名称，由导出的 `NewXxxRepository` 返回接口。Service 只依赖 Repository 接口，Handler 不得直接访问数据库或 GORM。

## 3. Qt 界面与交互规范

- 使用清爽、紧凑、专业的桌面应用风格；以可用性为先，不照搬现有商业聊天软件，不生成其品牌、精确界面或资产。
- 明确使用左侧工具导航、会话列表、主聊天区的布局；一致字号、间距、图标、颜色和组件高度，明确未读数、发送中/失败、连接状态、空状态及文件传输进度。
- 避免大面积卡片、重阴影、鲜艳渐变、堆叠大圆角、花哨动画。普通控件圆角 0–4 px，消息气泡 4–6 px；不将所有按钮或输入框做成胶囊形状。不添加无意义徽章、标语及重复标题。
- 按规格中的 UI 细节实现，保证可缩放、高 DPI、中文/长内容、键盘操作、窗口尺寸变化；实际运行 Qt 客户端检查关键界面。不要用表情符号代替规范图标。

## 4. Git 与逐阶段交付（必须执行）

1. 开始先检查现有仓库、`git status`、构建环境和已有文件，不覆盖用户已有改动；未建立 Git 仓库时仅在确认的项目目录初始化本地仓库。
2. 按 `DEVELOPMENT_SPEC.md` 的 M0–M8 顺序完成；每次只修改一个相对独立的任务，先实现，再执行测试/构建，再检查 `git diff`，最后暂存本任务的明确文件并做本地 commit。
3. 每个里程碑至少一个有意义的提交，可以拆成多次小提交；不在开发结束才集中提交全部代码。允许使用 `feat`、`fix`、`refactor`、`docs`、`test`、`chore` 等 Conventional Commits 英文类型前缀，**实际提交描述必须使用简体中文并明确说明本次实现或修复的内容**，例如 `feat(auth): 实现用户登录与JWT认证`。不得提交空壳代码冒充完成，不强推、不擅自改写历史、不创建远程仓库或 push；保留他人未提交改动。
4. 每个阶段在仓库外的本地进度文件 `../IM-Go-LocalDocs/PROGRESS.md`（相对仓库根目录）记载完成项、实际执行命令与结果、剩余事项及限制。禁止记录明文凭据和真实聊天数据。能运行的测试必须实际运行；没有环境导致的阻塞写清楚，不伪造测试结果、参数、截图或性能数据。缺少外部服务时继续完成可验证的独立工作，但不要把集成验收标为已通过。
5. 开始下一阶段前查看前一阶段验收。最终交付需包含源码、SQL、配置模板内容说明、Docker/Nginx 部署方案、Qt 构建运行说明、接口/协议说明、测试命令及实测结果。

## 5. 不可省略的验收

- 单机及至少两个 Go 节点真实互发消息；确认两客户端连接不同 node_id，而不是仅模拟调用。Nginx 负责新连接负载均衡，Redis 负责目标节点路由。
- 两个客户端可登录、注册/查找好友、创建会话、发收消息、加载历史、正确显示未读、群聊及文件传输（按阶段完成）。
- 被确认入库的消息在断线、Kafka 暂时不可用、Redis Pub/Sub 漏通知、重复、乱序情况下最终可从 MySQL 恢复。Outbox 与 messages 同事务；有限退避重试、失败保留，不能宣称 exactly-once。
- Qt 四个同步触发条件必须实现：登录、重连、检测 seq 缺口、周期对账；统一 SyncManager，同会话合并并发同步请求，SQLite 持久化后才能更新连续游标及确认送达。
- 正常退出与节点故障时不遗留误删的新路由；验证重复发送仅入库一次、越权访问拒绝、慢连接不会拖垮其他用户；Qt 界面符合规范且实际可操作。

如果某项需求与本规格冲突、会牵涉真实服务写入、需要重大架构或技术栈变更，先说明原因并征求项目所有者意见。一般实现细节可根据实际代码合理调整，记录理由，不自行改变范围。

## 6. Monorepo 结构与维护原则

仓库顶层职责固定如下：

- `server/`：Go 服务端、独立 `go.mod`、唯一配置 `config.yaml`、建表脚本与数据库初始化资源。
- `client/qt/`：独立 CMake 工程的 Qt 6/C++17 桌面客户端，含业务逻辑、网络、模型、存储、界面、资源与 Qt Test。
- `api/`：前后端共享的 HTTP/WebSocket 契约与示例。
- `deploy/`：Docker Compose、镜像构建、Nginx 与分布式部署配置。
- `docs/` 只保留 `API.md`、`SERVER_DESIGN.md` 和 `SERVER_GUIDE.md`。进度、内部审查、验证记录、界面优化方案和设计稿保存在仓库外的 `../IM-Go-LocalDocs/`，不提交到 Git。
- `scripts/`：可重复执行的构建、测试、部署和运维脚本。
- 仓库根目录只保留全局说明、规格、忽略规则及必要的全局工具配置。

重构前先检查依赖和影响，不因代码由之前的开发者或 Agent 编写就默认正确；确认问题后主动修复，优先复用正确代码，避免无意义的大规模重写。不得覆盖用户已有改动、删除有效数据或凭据，不使用破坏性 Git 历史操作。每次独立功能或修复通过验证后做原子化中文提交，并同步维护仓库外的本地进度记录、相关接口文档和测试。
