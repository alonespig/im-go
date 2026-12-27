# 分布式即时通信系统 — Agent 开发实现规格 V2.0

**状态：** 待实现。**目标：** 将本文作为可直接执行的开发任务书，由编码 Agent 按里程碑实现、测试并提交代码。本文吸收聊天讨论的最新决定，覆盖原 V1.0 Word 文档中被调整的部分。

## 0. 接手方法与交付范围

将 `AGENTS.md` 与本文放入空白或现有项目根目录，编码 Agent 先检查仓库和本机工具，再按第 13 节顺序完成。禁止一次性生成一堆未经验证的业务代码，也不要只生成界面演示、伪接口或静态数据。实现优先级如下：

- **P0：** 基础框架、登录/注册、用户查询、最小好友关系、单聊、会话列表、WebSocket、本地/跨节点通信、入库、Outbox/Kafka、离线补拉、Qt 客户端四种同步触发、读写确认和去重。P0 完成后应可独立使用和部署。
- **P1：** 群聊、完整好友申请管理、图片/文件传输（使用自建 MinIO）、送达与已读展示、基本限流、监控与测试。均是本项目计划范围，不可把 P1 全部当成永久不做的功能。
- **P2（本版不做）：** 微服务、Kubernetes、多设备同时在线、端到端加密、视频/语音通话、消息撤回/物理删除、全文搜索、生产级中间件高可用。

所有参数是初始工程决策，性能目标为**待实测**。开发中遇到缺少服务地址、凭据或实际 SDK 环境时，使用本地隔离依赖进行测试或明确记录缺失，不假设已可访问真实环境。

## 1. 技术栈与分布式架构

| 层 | 固定选型 | 说明 |
|---|---|---|
| Go CLI/配置 | Cobra、Viper、YAML | 根目录唯一 `config.yaml`，强类型结构体映射 |
| HTTP/实时 | Gin、Gorilla WebSocket | HTTP 业务/补拉，WS 实时消息 |
| MySQL | MySQL、GORM | 事务、约束、消息事实源；关键 SQL 显式执行 |
| Redis | go-redis/v9 | 路由、心跳 TTL、缓存、Pub/Sub 节点通知 |
| Kafka | kafka-go | 消息创建事件、异步分发、消费组、重试 |
| 对象存储 | 自建 MinIO、MinIO Go SDK | 私有 Bucket，文件内容与 DB 元数据分离 |
| 日志/认证 | Zap、JWT、标准 Go error 链 | 统一 Logger、AppError、参数校验、会话鉴权 |
| Qt | Qt 6 / C++17 / Widgets / CMake | Qt Network、Qt WebSockets、Qt SQL (SQLite)、Qt Test |
| 部署 | Nginx / Docker Compose | 应用节点横向扩容；开发阶段中间件可用单实例 |

```text
   Qt 客户端 A / B（HTTP + WebSocket）
                   |
             Nginx 入口
                /     \
         Go Node 01   Go Node 02    ... 同一个 Go 程序
            |  \       /  |
            |   \     /   |
            +--- MySQL ---+  消息与 Outbox 同事务
            +--- Kafka ---+  消费组异步分发
            +--- Redis ---+  全局用户路由 + 节点实时通知
            +--- MinIO ---+  图片/文件对象
```

Nginx 通过 `upstream` + `least_conn` 将新连接分配给任意 Go 节点；已建立的 WebSocket 连接继续绑定原节点，不是每条消息重新负载均衡。共享 Redis 将 user_id 映射到 node_id/conn_id，定位其他服务器上的用户。Kafka 消费者不一定运行在接收者所在节点，因此由消费者查 Redis 路由并向目标节点的 Pub/Sub 频道通知；节点查询本地 Hub 后推送 Qt。Pub/Sub 不持久化，漏通知由 MySQL 增量同步修复。单实例 MySQL/Redis/Kafka/Nginx 是可用性单点，严禁声称整个系统具有生产级高可用。

### 1.1 核心数据流

```text
Qt 发送 → WS Handler → MessageService → MySQL 事务(messages + outbox)
                                   ↓ 提交后 message.accepted → Qt 发件方
Outbox Worker → Kafka(im.message.created) → Consumer/Dispatcher
             → Redis 路由查询与目标节点通知 → Hub → WS → Qt 收件方
Qt 收件方 SQLite 保存 → message.delivered / message.read → 服务端游标
任何漏推送 / 断线 / 缺序号 → HTTP 会话对账 → 增量补拉 MySQL → SQLite 去重
```

不采用 Kafka 按用户动态创建 Topic 或每节点一套独立消费者组广播所有消息。所有 Go 节点使用同一 Kafka 消费组，Redis 负责最终目标节点通知。

## 2. 目录、层之间责任和代码约定

```text
distributed-im/
├── main.go
├── cmd/
│   ├── root.go              # Cobra Execute，组织命令
│   └── server.go            # 读取 config.yaml、调用 app；可覆盖 node-id/port
├── config.yaml              # 唯一配置文件；真凭据本地保存，gitignore
├── internal/
│   ├── api/
│   │   ├── handler/         # HTTP/WS 握手与消息接入
│   │   ├── response/        # 泛型 Result、HTTP 输出与 errcode 映射
│   │   ├── middleware/      # 鉴权、request_id、访问日志、recovery、限流
│   │   ├── router/          # Gin 路由分组与注册
│   │   ├── dto/             # 请求参数/响应结构
│   │   └── mapper/          # Model/业务结果 → DTO，纯转换函数
│   ├── app/                 # 初始化、依赖注入、启动/停止
│   ├── service/             # auth/user/friend/conversation/message/group/file
│   ├── repository/          # MySQL 访问、事务相关方法
│   ├── model/               # GORM 实体模型
│   ├── im/                  # Hub/Client/Protocol/Route/Dispatcher
│   ├── worker/              # Outbox Worker、Kafka 消费者
│   └── infrastructure/
│       ├── mysql/
│       ├── redis/
│       ├── kafka/
│       └── minio/
├── pkg/
│   ├── config/              # Config 及子结构体、Viper 加载和校验
│   ├── logger/              # 统一 Zap 封装
│   ├── errcode/             # AppError、New、预定义错误码
│   ├── jwt/
│   └── utils/               # 仅真正可复用工具，不堆无关业务逻辑
├── sql/init.sql             # 建表、索引、约束；不拆迁移组件
├── deployments/             # Dockerfile、compose.yaml、nginx.conf
├── client/                  # Qt CMake 工程（见第 10 节）
├── tests/                   # go test、跨节点集成及故障测试
├── docs/                    # API.md、SERVER_DESIGN.md、SERVER_GUIDE.md
├── go.mod / go.sum
├── AGENTS.md / DEVELOPMENT_SPEC.md
└── README.md
```

调用规则：Handler → Service → Repository/基础设施接口；Service 不依赖 API 层。Mapper 不使用 Gin Context、不产生响应副作用；Response 只处理 HTTP 输出，WS 错误由协议层映射。App 负责实例化依赖，业务模块不反复初始化连接池。IM Hub 不承担数据库业务事务；Worker 通过 MessageService 或特定 Dispatcher 访问必要业务能力。不要为了架构额外创建大量仅单行转发的类型；避免全局状态和循环包依赖。

## 3. 命令行、配置、错误和日志

### 3.1 Cobra 与 Config

只提供当前需要的 root/server 命令，`main.go` 调用 `cmd.Execute()`。命令 `go run . server` 从工作目录读取 `config.yaml`，启动服务；可支持 `server --node-id node-02 --port 8082` 这两个覆盖参数，便于本机部署多个实例，不创建 config.dev/prod 等文件。Docker 中每节点可使用同一份配置结构和不同 CLI node-id。命令内不写核心业务逻辑，不实现 migrate/version。

`Config.Load` 通过 Viper `ReadInConfig` / `Unmarshal` 将每个子模块映射到带 `mapstructure` 标签的强类型结构体，通过校验检查端口、mode、node_id、必要的连接参数。仅使用 `server.mode` 配置 Gin 模式，不另设 env 或 gin_mode；`gin.SetMode(cfg.Server.Mode)` 必须在构建 Engine 前执行。密码、密钥直接写入本地 config.yaml（用户明确要求），不开发额外环境变量读取系统；真实文件必须 `.gitignore`。README 或本文提供使用说明及以下占位模板，禁止把实际密钥提交 Git。

```yaml
server:
  port: 8080
  mode: debug
  node_id: node-01
mysql:
  host: 127.0.0.1
  port: 3306
  username: root
  password: "<填写本地密码>"
  database: distributed_im
redis:
  addr: 127.0.0.1:6379
  password: ""
  db: 0
kafka:
  brokers: ["127.0.0.1:9092"]
  topic: im.message.created
  group_id: im-dispatch-v1
minio:
  endpoint: "127.0.0.1:9000"
  access_key: "<自建 MinIO Access Key>"
  secret_key: "<自建 MinIO Secret Key>"
  bucket: im-files
  use_ssl: false
jwt:
  secret: "<生成安全随机密钥>"
  expire: 24h
logger:
  level: debug
  format: console
```

以上 24h 是开发示例；非本地部署宜缩短 access token 生命周期，refresh token 默认 7 天并轮换。其他参数初版使用集中命名常量，避免无限增加配置项；心跳 30s、路由 TTL 90s、发送队列 256、文本 8 KiB、群 100 人、HTTP 分页最大 100、周期对账 30s、Outbox 扫描约 1s、自动重试上限 10 次。不得硬编码真实密钥。

### 3.2 错误码与 AppError

`pkg/errcode/error.go` 定义 `AppError{Code int, Message string, cause error}`，`New(code, message) *AppError`，`Error() string`，`Unwrap() error`，`Wrap(cause error) error`，`Is(target error) bool`。`Wrap(nil)` 返回 nil，非 nil 返回保留相同业务码/安全消息的新实例，禁止修改预定义全局错误。`Is` 比较同类型业务码，`Unwrap` 返回底层 cause。`errors.As` 能提取 AppError；非 AppError 对外映射通用内部错误。`code.go` 统一 `ErrXxx`，根据下表注册 HTTP 状态。

| 示例码 | 业务意义 | HTTP |
|---|---|---|
| 0 | 成功 | 200/201 |
| 10001 / 10002 | 无效参数 / 内部错误 | 400 / 500 |
| 10003 / 10004 | 限流 / 暂时不可用 | 429 / 503 |
| 11001 / 11002 / 11003 | 未登录 / Token 过期 / 无权限 | 401 / 401 / 403 |
| 12001 / 12002 / 12003 | 用户不存在 / 凭据错误 / 用户名重复 | 404 / 401 / 409 |
| 13001 / 13002 | 非好友 / 好友申请冲突 | 403 / 409 |
| 14001 / 14002 | 会话不存在 / 非会话成员 | 404 / 403 |
| 15001 / 15002 | 消息 ID 幂等冲突 / 消息负载错误 | 409 / 400 |
| 16001 | 群成员数量或角色限制 | 409/403（细分码） |
| 17001 / 17002 | 文件上传失败 / 文件超限或不合法 | 503或500 / 413或400（细分码） |

错误码范围：100xx 通用、110xx 认证、120xx 用户、130xx 好友、140xx 会话、150xx 消息、160xx 群组、170xx 文件。实现时细分歧义码并更新接口文档。错误码与 HTTP 状态由 Response 显式映射，不能用数据库错误文案作为业务消息。

`pkg/logger` 统一 Zap 初始化、日志级别、格式以及可附带字段的 logger；避免打印 JWT、密码、MinIO 密钥、消息正文、完整用户敏感信息。业务层包装错误，边界层选择记录一次；request_id 由 middleware 生成或校验，所有响应携带。

### 3.3 泛型 Response 与 DTO/Mapper

```go
type Result[T any] struct {
    Code      int    `json:"code"`
    Message   string `json:"message"`
    Data      T      `json:"data"`
    RequestID string `json:"request_id,omitempty"`
}
```

包级泛型函数 `response.Success[T](c, data)`（可增加统一成功状态参数），`response.Fail(c, err)` 使用 `errors.As` 后映射 HTTP 状态，返回 `Result[any]`，错误时 data 为 null。分页通用 `PageResult[T]` 用于普通列表，消息增量页用 `CursorPage[T]{Items, HasMore, NextSeq}`，不计算昂贵的全量 Total。`mapper.ToUserResponse` 等函数只构建 DTO，不暴露 password_hash、refresh_hash、底层错误或 ORM 私有字段。所有 ID/seq DTO 字段都为十进制字符串。

## 4. MySQL 详细数据库规格（Agent 实现 sql/init.sql）

采用 MySQL InnoDB、utf8mb4，`DATETIME(3)` 统一 UTC；主键/外键 ID 为 `BIGINT UNSIGNED`，单体多实例共享数据库并使用自增 ID，无需引入雪花 ID。除 UUID 事件主键及联合主键之外，独立数字 id 主键皆为 AUTO_INCREMENT。除标明 NULL 外均非空。创建顺序符合 FK 依赖，不做全库 DROP/TRUNCATE，不对真实数据自动重建；`CREATE TABLE IF NOT EXISTS` 或明确初始化流程。GORM Model 与 SQL 一致，不能靠 AutoMigrate 隐式产生与规格冲突的索引。下文 PK=主键，UQ=唯一索引，FK=外键。

### 4.1 用户、认证、好友

| 表 | 字段（类型、约束） | 索引与规则 |
|---|---|---|
| `users` | id BIGINT PK AUTO_INCREMENT；username VARCHAR(32)；password_hash VARCHAR(255)；nickname VARCHAR(64)；avatar_key VARCHAR(255) NULL；status TINYINT 默认1；created_at, updated_at DATETIME(3) | UQ(username)，用户名小写归一化、非空；密码采用 Argon2id 或 bcrypt，不存明文 |
| `user_sessions` | id BIGINT PK；user_id BIGINT FK；device_id VARCHAR(64)；refresh_hash CHAR(64)；expires_at DATETIME(3)；revoked_at DATETIME(3) NULL；created_at DATETIME(3) | UQ(refresh_hash)，INDEX(user_id,revoked_at)；JWT 携带 uid、sid、exp，刷新令牌随机生成、仅存哈希、轮换 |
| `friend_requests` | id BIGINT PK；requester_id BIGINT FK；target_id BIGINT FK；remark VARCHAR(255) 默认空；status TINYINT（0 pending、1 accept、2 reject、3 cancel）；created_at, updated_at | INDEX(target_id,status,created_at)；禁止向自己申请、重复待处理可采用生成列 pending_pair UQ 或用户对锁；接受时同事务创建 friendship |
| `friendships` | user_low_id BIGINT FK；user_high_id BIGINT FK；created_at DATETIME(3) | 联合 PK(low,high)，low < high；INDEX(high,low)；双向好友一行；删除只影响后续发送权限 |

### 4.2 会话、群组、成员

| 表 | 字段（类型、约束） | 索引与规则 |
|---|---|---|
| `conversations` | id BIGINT PK；type TINYINT（1 单聊、2 群聊）；name VARCHAR(64) NULL；avatar_key VARCHAR(255) NULL；owner_id BIGINT FK NULL；next_seq BIGINT 默认1；last_message_id BIGINT NULL；last_message_at DATETIME(3) NULL；created_at, updated_at | next_seq 表示下一条可分配 seq；last_message_id 可作为冗余引用，首版避免循环 FK；群主属于会话成员 |
| `direct_pairs` | user_low_id BIGINT FK；user_high_id BIGINT FK；conversation_id BIGINT FK | PK(low,high)；UQ(conversation_id)；有序用户对保证唯一单聊，创建会话及两成员同事务 |
| `conversation_members` | conversation_id、user_id BIGINT FK；role TINYINT（0 普通、1 管理、2 群主）；joined_seq BIGINT 默认0；left_seq BIGINT NULL；last_delivered_seq BIGINT；last_read_seq BIGINT；mute TINYINT 默认0；joined_at、updated_at DATETIME(3) | 联合 PK(conversation_id,user_id)；INDEX(user_id,left_seq,conversation_id)；创建/加入时游标初始化为 joined_seq；当前成员 left_seq IS NULL |

单聊必须存在好友关系才允许新发送；解除好友后原会话历史保留，禁止新的发送。群聊权限：当前成员能发送/查询，群主管理成员；管理员邀请/移除普通成员；群主退出前转让或解散（初版允许明确禁止未转让退出，不实现解散历史删除）。加入时持会话行锁将 `joined_seq` 设为当时 `next_seq - 1`；新成员只看 seq > joined_seq。移除/退出使用同一会话行锁写 left_seq，立即撤销访问及新的通知权限。初版重新入群重置 joined_seq 与游标，不恢复旧历史，Qt 应清除旧会话缓存并从新边界开始。群员限制 100。

### 4.3 消息、Outbox、附件

| 表 | 字段（类型、约束） | 索引与规则 |
|---|---|---|
| `messages` | id BIGINT PK AUTO_INCREMENT；conversation_id BIGINT FK；sender_id BIGINT FK；client_msg_id CHAR(36) UUID；seq BIGINT；msg_type TINYINT（1 文本、2 图片、3 文件、4 系统）；content JSON；created_at DATETIME(3) | UQ(sender_id,client_msg_id)；UQ(conversation_id,seq)。同 UUID 同会话/类型/正文才可认定为幂等重试，否则返回冲突 |
| `message_outbox` | event_id CHAR(36) PK；message_id BIGINT FK；conversation_id BIGINT FK；event_type VARCHAR(48)；payload JSON；status TINYINT（0待发、1投递中、2已发布、3失败）；attempts INT；next_retry_at DATETIME(3)；lease_until DATETIME(3) NULL；claim_token CHAR(36) NULL；created_at；published_at DATETIME(3) NULL | UQ(message_id)（本版 message.created 只有一条）；INDEX(status,next_retry_at)、INDEX(status,lease_until)；发布时 compare claim_token，租约过期可重新领取 |
| `attachments` | id BIGINT PK；uploader_id BIGINT FK；message_id BIGINT FK NULL；object_key VARCHAR(255)；file_name VARCHAR(255)；mime VARCHAR(100)；size_bytes BIGINT；sha256 CHAR(64)；status TINYINT（0待上传、1就绪、2已绑定、3已删除）；created_at DATETIME(3) | UQ(object_key)，INDEX(message_id)；只有本人 ready 的附件才能绑定发送；message_id 与 status 更新和消息写入同事务 |

消息内容示例：文本 `{"text":"你好"}`；文件或图片 `{"attachment_id":"901"}`。系统消息同步使用 seq，普通客户端不能自称系统消息。会话每个可见 seq 都应在 MySQL 中存在，本版不物理删除消息；将来撤回使用保留序号的 tombstone，不产生不可补拉缺口。

### 4.4 事务与查询约束

一次消息发送：开始事务 → 锁 `conversations` 目标记录（`SELECT ... FOR UPDATE`）→ 核验当前成员与好友权限及附件 → 查幂等键 → 读取 next_seq → 插入 messages、更新 next_seq=next_seq+1 与 last_message 字段、绑定附件（若有）、插入 Outbox → 提交。唯一索引保护并发跨会话 UUID 冲突；冲突后回滚并查已有记录校验，返回相同 ID/seq 或明确冲突。不能先给客户端假成功，也不能先发 Kafka 后入库。

历史查询始终带 conversation_id、当前成员权限及 seq > joined_seq 的可见范围。向后翻页 `seq < before_seq ORDER BY seq DESC LIMIT n`；向前同步 `seq > after_seq ORDER BY seq ASC LIMIT n`；取 n+1 条判定 has_more。after/before 互斥，单页默认 50/最大100，响应序号及 ID 为字符串。未读：数量可先按 `seq > max(joined_seq,last_read_seq)` 且 sender_id != 当前用户统计，后续可缓存，不以客户端未读数为数据库真值。

## 5. Redis、Kafka 和节点路由

### 5.1 Redis 路由和频道

| Key | 类型 | 内容与约束 |
|---|---|---|
| `im:route:{uid}` | String JSON | node_id、conn_id、session_id；TTL 90s；30s 心跳续期 |
| `im:node:{node_id}` | String | 实例启动标识/存活状态，TTL90s；同名节点不能继续互相覆盖 |
| `im:notify:{node_id}` | Pub/Sub 频道 | message_id、conversation_id、seq、user_id、conn_id；内容可选轻量元数据 |
| `im:kick:{node_id}` | Pub/Sub 频道 | 指定 uid、旧 conn_id；只结束该旧连接 |
| `im:cache:user:{uid}` | Hash | 昵称等非敏感信息；更新后失效，TTL 可后期添加 |
| `im:rate:{uid}:send` | String/计数器 | 可选限流（初版发送20条/s，可实际压测调整） |

发布节点 ID 每次启动必须唯一（配置 node_id 可加启动标识或拒绝同名活跃实例）。单用户单活跃 WS：新连接原子替换 Redis route，得到旧路由并通知旧节点关闭。心跳续租以及退出清理必须 Lua 比较 conn_id，避免旧连接断开删掉新路由。旧连接若续租/发送时发现 route 不再匹配应主动结束。Hub 本地映射并发安全；目标节点收到通知再次检查 conn_id，不将消息发给过期连接。Redis 不存 WebSocket 对象，不把消息历史保存在 Redis 中。Redis 暂不可用时拒绝建立不能正确路由的新连接；已入库消息可由 HTTP 恢复。

### 5.2 Kafka

Topic `im.message.created`，初始建议 6 partitions、开发单 broker replication factor 1；同一组 `im-dispatch-v1`。事件：

```json
{"version":1,"event_id":"<uuid>","event_type":"message.created","message_id":"10086","conversation_id":"42","seq":"17","created_at":"2026-12-25T12:00:00.000Z"}
```

Producer 的 key = conversation_id（统一分区算法），等待 broker 确认后才更新 published（acks=all；单 broker 不代表容灾）。Consumer 按 `message_id` 查询权威消息/当前合法可见接收成员，按当前 Redis route 分组通知目标节点，离线用户跳过通知。用户可在离线后补拉；PUBLISH 返回没有订阅者时也不将消息视为永久丢失。暂时数据库/Redis 失败退避重试，成功处理后才提交 Kafka offset；使用手动提交（例如 kafka-go FetchMessage + CommitMessages），不能自动提交尚未处理消息的 offset。简单单循环或按分区有序消费；禁止并行完成高 offset 导致未完成的低 offset 被跨过。对于不可恢复格式错误，可靠记录/写入可选 DLQ 后提交，DLQ 重放需人工工具（P1）；不要无限阻塞正常分区或丢弃未确认任务。

Kafka 分区只保证日志内顺序；Outbox 多实例发布会乱序，业务顺序始终以 MySQL seq 为准。Kafka/Redis 的确认不等于客户端送达，允许重复通知。不要因客户端已经主动补拉便删除未投递的 Outbox 事件；下游可基于已确认连续送达游标跳过冗余实时通知，但该优化不属于 P0 必需。

## 6. Outbox、ACK 和消息状态

后台 Worker 周期扫描 pending、到期重试和租约超时 publishing 记录。使用短事务 `SELECT ... FOR UPDATE SKIP LOCKED` 领取有限批次、写 claim_token/lease_until、提交后才发 Kafka；成功按 token 更新 published，失败增加 attempts、设 next_retry_at 并释放领取状态。单独考虑进程取消、超时、发布成功却未更新 DB 的重复发布情况。event_id 每次重试保持不变，不重新插入聊天消息。

重试使用指数退避 1、2、4、8、16、32、60 秒上限 + 随机抖动；首次投递失败后最多自动重试 10 次（一次正常初始投递 + 最多 10 次重试，attempts 统计总投递次数；第 11 次失败后不自动重试）。成功停止；不可恢复或超预算标记 failed，不删除事件，记录触发原因/日志；服务恢复后可在不引入新 CLI 子命令的情况下由受控维护流程将失败记录重新标记待投递。初版不要求复杂的自动熔断/死信系统。Kafka 故障时发送方已提交 MySQL，仍可收到 accepted；收件方周期同步可先获得消息，Outbox 后续仍然允许继续投递，Qt 幂等去重。对不可确定提交结果的超时返回可重试状态，客户端使用同 UUID 重试，不宣称消息已丢失。

| 确认 | 何时发生 | 意义 |
|---|---|---|
| message.accepted | MySQL 消息及 Outbox 提交成功后 | 用户已发送，不保证已收到 |
| broker ACK/consumer offset | Kafka 记录写入及消费者处理后 | 异步事件进度，不是客户端 ACK |
| message.delivered | 接收方 Qt SQLite 连续区间持久化后 | 服务端累积推进 last_delivered_seq |
| message.read | 用户阅读当前会话且连续区间已持久化 | 服务端累积推进 last_read_seq |

ACK 只能在当前有效成员可见边界内单调增加，保持 `joined_seq <= last_read_seq <= last_delivered_seq <= last_visible_seq`。Qt 可以在 HTTP 补拉后也发送 delivered ACK；若 WS 断开，重连后补报。服务端 ACK 是用户级聚合状态，不能当成新设备 SQLite 已保存的游标。单聊 P1 通过 `receipt.changed` 通知送达/已读，群聊首版显示自己发送状态和自己的未读，不做每个成员的复杂已读清单。

## 7. HTTP API（交付时固定接口文档及示例）

统一前缀 `/api/v1`、JSON UTF-8，除注册/登录/刷新/健康检查外要求 Bearer JWT；HTTP 错误状态与 Result 业务码一致。服务端从认证身份推导 sender_id/uploader_id，不接受客户端覆盖身份。统一数据字段 snake_case。`{id}` 均为十进制字符串。列表按需要分页，参数校验明确。

| 方法与路径 | 请求 | 成功 data / 注意 |
|---|---|---|
| POST `/auth/register` | username,password,nickname | user DTO |
| POST `/auth/login` | username,password,device_id | user, access_token, refresh_token, expires_at |
| POST `/auth/refresh` | refresh_token | 轮换后的 access/refresh；旧 refresh 失效 |
| POST `/auth/logout` | 当前 sid | null；吊销会话并结束相应 WS |
| GET `/users/me` | — | user DTO |
| GET `/users/search?q=` | q、分页 | user list，不暴露隐私字段；限流 |
| POST `/friends/requests` | target_user_id,remark | friend_request DTO |
| GET `/friends/requests` | received/sent、status、分页 | request list |
| PATCH `/friends/requests/{id}` | action: accept/reject/cancel | 更新 DTO；接受 DB 事务 |
| GET `/friends` | — | friend list |
| DELETE `/friends/{user_id}` | — | null |
| POST `/conversations/direct` | peer_user_id | 已有或新会话 DTO |
| POST `/conversations/group` | name,member_ids | group conversation DTO；P1 |
| GET `/conversations` | — | 所有当前可访问会话的轻量摘要，包含 joined_seq、last_seq、last_read_seq、unread_count、last_message、last_message_at；有分页时客户端须处理完整分页 |
| GET `/conversations/{id}/members` | — | members |
| POST `/conversations/{id}/members` | member_ids | 增加成员；P1 |
| DELETE `/conversations/{id}/members/{uid}` | — | 退群/移除；P1 |
| GET `/conversations/{id}/messages` | after_seq 或 before_seq，limit | items, has_more, next_seq；每条 message DTO 有 id, conversation_id, sender_id, client_msg_id, seq, msg_type, content, created_at |
| POST `/files/upload` | multipart/form-data file | 附件 DTO/id；P1 |
| GET `/files/{id}/download` | — | 身份及会话权限检查后，服务端流式代理下载；P1 |

`GET /healthz` 只代表进程存活；`GET /readyz` 反映当前节点是否准备承接新连接，以及必要依赖/路由订阅初始化情况。Kafka 暂时故障但 DB 正常时可让发送保持可用（Outbox 兜底），详细状态在日志中记录，不应一律将全部业务判不可用。

## 8. WebSocket 协议与实时连接

`ws://host/ws` 本地调试，实际部署 `wss://`。Qt 使用带 Authorization Header 的 `QNetworkRequest` 发起握手；JWT 校验签名、exp、uid、sid、会话吊销及用户状态，连接到期或被吊销后关闭并刷新/重新登录。服务端 `auth.ready` 返回 uid、node_id、conn_id、server_time（UTC），测试可据此确认连接了不同节点。协议包统一 `v:1`、`type`、`request_id`（关联请求）、`data`。

| type | 方向 | data 必需字段与语义 |
|---|---|---|
| auth.ready | S→C | uid、node_id、conn_id、server_time |
| message.send | C→S | client_msg_id(UUID)、conversation_id、msg_type(text/image/file)、content |
| message.accepted | S→C | client_msg_id、conversation_id、message_id、seq、created_at，返回原 request_id |
| message.push | S→C | message_id、client_msg_id、conversation_id、sender_id、seq、msg_type、content、created_at |
| message.delivered | C→S | conversation_id、through_seq；连续本地保存后才发送 |
| message.read | C→S | conversation_id、through_seq；阅读且已保存 |
| receipt.changed | S→C | conversation_id、user_id、delivered_seq、read_seq；单聊 P1 |
| error | S→C | code、message、retryable；原 request_id，关联原发送任务 |

示例：

```json
{"v":1,"type":"message.send","request_id":"r1","data":{"client_msg_id":"550e8400-e29b-41d4-a716-446655440000","conversation_id":"42","msg_type":"text","content":{"text":"你好"}}}
```

Ping/Pong 用 WebSocket 控制帧；服务端约 30s 心跳，read/write deadline，最大负载、速率限制，有界 `Send chan`。每客户端一读一写 Goroutine，只允许一个写协程执行正常数据写入；从 Hub 查询连接后不持锁执行网络/DB/Redis I/O。队列满时关闭慢连接，客户端重连同步。严格管理关闭顺序与 context，不能向已关闭 channel 投递。建立连接后 Hub 注册、Redis route 发布、ready 反馈；启动节点先订阅频道再对外 ready。身份有效期内如发现旧路由被替换，则旧连接结束。

## 9. 客户端可靠同步（必须实现的核心）

Qt 不依赖 Redis 或 Kafka，也不直接连接 MySQL。每个账号有独立的 SQLite 文件。**统一 `SyncManager`** 接收四个触发：

1. 登录成功：拉取会话摘要以及缺失范围；新账号缓存空时从会话 joined_seq 开始。
2. WebSocket 断线并完成重新认证：立即对账，同步后补发未确认待发送消息。
3. 实时消息 seq > last_contiguous_seq + 1：插入/缓冲当前帧，立刻补拉缺口；不得跳跃 ACK。
4. 正常在线每约 30 秒：轻量查询会话摘要，比较本地游标，仅对存在差异的会话补拉。

登录时如果同时触发首次 auth.ready，要合并为一次同步；任何触发都走同一个调度器。同一会话已有 in-flight 请求时合并/设置 dirty 标记，当前同步结束后重新比对，不开启重复网络请求。全局有限并行同步队列（例如 3 个会话），不阻塞 GUI。对话切换仅本地展示，后台恢复/进入聊天窗口触发为后续可选，不增加本版触发种类。网络暂时不可用时退避，不同层的同步请求都检查登录代次，以免账号切换后旧响应写入新账号 DB。

同步算法：读取服务端当前 last_seq 和 joined_seq；使用本地 `last_contiguous_seq`，按 after_seq + 分页递增拉取；实时 push 与 HTTP 结果都经过同一持久化函数，基于 server message_id 和 `(sender_id, client_msg_id)` 唯一键 upsert，对发送成功的 pending 行绑定真实 ID/seq；事务内只推进从 joined_seq 开始已存储的连续区间；提交 SQLite 后发送 delivered ACK。收到历史页或已存在推送不重复展示；排序以 seq，不用到达顺序/客户端时间。若当前成员被移除，删除/隐藏本地会话并停止该会话同步，禁止继续请求而绕过权限；重新加入时按新的可见边界重建缓存。

Qt 状态：Disconnected → Connecting → Syncing → Online；连接失败进入 Reconnecting（1/2/4/8 秒退避 + jitter，上限 30 秒），认证失效刷新后重新握手，刷新失败回到登录。用户发送时先生成 UUID 并将 pending_send/本地消息同事务写入，保持原 payload 与 ID，accept 后更新或合并；ACK 超时可以重发相同 UUID，永久业务错误显示“发送失败”，可重试场景不生成新 UUID。禁止从服务端 delivered_seq 直接推进一个空的新设备本地缓存。

### 9.1 SQLite 设计

| 本地表 | 主要字段与约束 |
|---|---|
| local_conversations | conv_id TEXT PK、name/type/avatar、joined_seq、last_seq、read_seq、unread_count、last_message_at |
| local_messages | local_id INTEGER PK、message_id TEXT UNIQUE NULL、sender_id TEXT、client_msg_id TEXT、conv_id TEXT、seq TEXT NULL、msg_type、content TEXT、created_at、state；UQ(sender_id,client_msg_id)，INDEX(conv_id,seq) |
| sync_cursor | conv_id TEXT PK、last_contiguous_seq TEXT；和消息入库同事务推进 |
| pending_send | client_msg_id TEXT PK、conv_id、payload、attempts、next_retry_at、created_at |

服务端 BIGINT UNSIGNED 使用 canonical decimal TEXT（无前导零）存储，Qt 比较可用 `quint64`；SQLite 若需要精确排序，按 `length(seq), seq` 而非字典序，确保 10 > 9；NULL 仅待发送未分配序号。每个账号隔离缓存，不将明文密码或 refresh token 写进 SQLite。初版 refresh token 可内存保存，用户关闭应用后再次登录；持久登录以后再用 OS 安全凭据存储。SQLite 事务和所有连接由所属线程使用；不要在 GUI 线程阻塞大量历史写入。

## 10. Qt 工程组织与视觉规范

```text
client/
├── CMakeLists.txt           # Qt6::Widgets、Network、WebSockets、Sql；Qt Test
├── src/
│   ├── main.cpp
│   ├── ui/                  # 登录、主窗、会话列表、聊天区、好友、群组、文件
│   ├── models/              # QAbstractListModel、消息对象、会话对象
│   ├── controllers/        # AuthController、ChatController、ConversationController
│   ├── managers/           # SyncManager、MessageManager、SessionManager
│   ├── network/            # HttpClient(QNetworkAccessManager)、WsClient(QWebSocket)
│   ├── storage/            # SQLite DAO / migrations / cache
│   └── protocol/           # DTO/编解码、协议版本、错误码
├── resources/               # 自己绘制或合法图标、统一 QSS、避免品牌资产
└── tests/                   # Qt Test：游标、去重、模型、协议、同步合并
```

### 10.1 桌面主界面布局（参考尺寸，不做固定死布局）

```text
┌──────────┬──────────────────┬─────────────────────────────────────────┐
│          │ 搜索 / 新建会话  │ 会话名称          资料 / 群组操作      │
│ 导航     ├──────────────────┼─────────────────────────────────────────┤
│ 消息     │ 头像 名称   时间 │                                         │
│ 联系人   │      摘要  未读  │    历史消息/日期与时间/收发气泡         │
│ 群组     │                  │                                 发送状态│
│          │ 其他会话列表     │                                         │
│          │                  ├─────────────────────────────────────────┤
│ 设置     │                  │ 附件按钮      文本输入盒        发送   │
└──────────┴──────────────────┴─────────────────────────────────────────┘
                         状态：在线 / 重连中 / 同步中
```

默认窗口约 1100×740（逻辑像素），最小约 900×600；导航条 52–60 px，会话列 250–300 px，可用 QSplitter 调节，聊天区伸展。顶部标题 44–52 px，下方编辑区可弹性增高；会话列表每行约 56–64 px，头像 32–36 px，留出摘要和未读角标空间。空状态只在没有选中会话时给必要指引。登录窗口简洁，常规用户名/密码输入、登录按钮和注册入口，不需要宣传页或装饰插画。

### 10.2 视觉方向、交互与细节验收

| 项 | 实现要求 |
|---|---|
| 风格 | 现代桌面工具、简洁克制、轻量；不要精确仿冒微信/QQ/其他商业产品；避免大面积卡片、强阴影和花哨动画 |
| 配色建议 | 背景 #F7F8FA、内容 #FFFFFF、主文本 #232B36、次文本 #687386、分隔线 #E3E7EB、强调 #3568B8（或一套相近中性蓝）；失败/异常红色清晰可辨；用同一 palette/QSS 管理 |
| 圆角 | 一般按钮/输入框 0–4px，消息气泡 4–6px，图片缩略图适度；不要 16–24px 大圆角、每个控件都胶囊化。未读数字的小角标可以圆形 |
| 排版/空间 | 系统字体，中文退回系统清晰中文字体；正文约 13–14px、会话标题 15–16px、辅助 11–12px（高 DPI 按逻辑尺寸）；4/8px 间距体系，对齐齐整 |
| 聊天气泡 | 左右对齐、适度背景区分、长文本自动换行，气泡宽度不超过聊天区约 75%；不强制用整屏卡片；内容与时间/状态标签留空 |
| 图片/文件 | 图片缩略图带合法尺寸限制；文件名、大小、下载按钮、上传进度、失败重试；不显示无意义徽章 |
| 交互 | 回车发送、Shift+Enter 换行（在设置可调整）；键盘 Tab 顺序合理；发送按钮空输入禁用；切换、清理输入、请求中、失败、重连有真实反馈 |
| 异常及边界 | 长名字省略、长正文换行、同一账号重连不清空历史、滚动加载旧历史维持锚点、新消息不强制打断向上浏览、空页面有必要提示 |

用 QSS 统一定义控件样式，避免散落大量硬编码样式；按真实交互实现按钮而非静态装饰。不得依赖颜色作为唯一状态提示；标签/图标辅助，并支持高 DPI、对比度及键盘。至少检查登录、好友/申请、会话列表、单聊、群聊、图片/文件下载、加载/错误/离线状态及最小窗口。实际运行 Qt 后检查截图与交互，不能只构建通过就声称界面完成。

## 11. MinIO、自建服务与附件流程

MinIO 是用户已经独立搭建的基础设施，Go 使用 MinIO SDK 初始化 Client，读取 `config.yaml` 的 endpoint/access_key/secret_key/bucket/use_ssl。应用启动可检查 Bucket 是否可用；默认不删除、更改既有 Bucket，不为真实环境自动赋予公开读取权限，不测试写入用户的真实数据。需要真实地址/密钥后由用户提供，先实现接口与隔离测试。P1 允许独立临时 MinIO 仅用于本地集成测试，不代替正式自建 MinIO。

上传：Qt 通过 HTTP multipart → FileHandler 验证已认证、大小（初定图片10 MiB、普通文件20 MiB）、MIME/内容及文件名长度 → FileService 生成 UUID 对象 Key（不可使用客户端原始路径） → MinIO 存内容，计算 SHA-256 → MySQL 标记 attachment ready。对象上传成功但元数据入库失败则做安全补偿删除该刚创建对象或记录孤儿供清理；数据库未 ready 不允许引用。发送文件消息时核验本人上传且未绑定，在消息事务中绑定 message_id。MinIO 不存聊天元数据，DB 不存文件正文。

下载：未绑定的对象仅上传者可下载；绑定后检查当前用户是消息会话有效成员且 seq 在可见范围，经 Go 代理流式下载；不暴露 MinIO 访问密钥。使用 `Content-Disposition` 与安全文件名，不接受任意对象 key 参数。若后期需要减轻流量再扩展短时签名 URL（前提客户端可访问正确签名域名）；本版先使用服务端鉴权下载，避免服务内网 URL 无法到达 Qt 的问题。

## 12. 安全、部署、观测、测试

### 12.1 安全和部署

- JWT 签名密钥真实随机、验证过期和 sid；登录时密码带盐哈希，不能查询/返回明文。验证一切 ID 来源及权限：非成员不能发/查/下载；客户端提供的 sender_id 不可信；好友删除限制新单聊。HTTP 参数绑定、SQL 参数化；认证/搜索/消息发送适当限流。
- 本地调试允许 HTTP/WS；非本地使用 HTTPS/WSS。Nginx 对 `/api/` 普通代理、`/ws` 明确转发 Upgrade 与 Connection、HTTP/1.1、合理 read timeout > 心跳周期（如120s）。使用 `least_conn`，在上游失败时仅新连接选择可用节点；已经断开的 WS 由 Qt 自动重连，不能宣称自动无损迁移连接。
- `deployments/compose.yaml` 可同时部署两份同构 Go 服务、Nginx、开发 MySQL/Redis/Kafka；配置应与容器地址一致、依赖中间件不暴露公网。自建 MinIO 作为外部服务连接，独立测试可用另一个临时容器。服务 graceful shutdown：停止接受新连接和任务，取消 worker、关闭 WebSocket 和连接池；租约过期任务允许其他节点恢复。
- 用 Zap 和基本健康接口记录 node_id、连接计数、消息延迟、outbox_pending/failed、Kafka lag（可用客户端指标或观测工具）、重连次数、队列溢出、同步缺口；Prometheus/Grafana 可在基础完成后加，初版不为了监控改架构。

### 12.2 必测用例与完成标准

| 用例 | 验收条件 |
|---|---|
| 单元测试 | AppError.New/Wrap/Is/As、mapper 不泄露字段、response 错误码、配置校验、序列比较、重复与合并同步逻辑 |
| auth | 注册、登录、错密、重复用户名、过期/刷新、登出吊销、越权校验；密码只存哈希 |
| 数据一致性 | 同 UUID 并发发送只生成一条 messages 和一条 Outbox；不同正文冲突；会话 seq 唯一连续；事务失败不返回 accepted |
| 双节点互发 | A/B 的 auth.ready node_id 确认不同；实时发收、MySQL 记录、Redis route、Kafka 消费可观察；同节点亦正常 |
| Outbox 故障 | 暂时停 Kafka，DB 提交并保留待发事件；恢复后发布；重复事件不重复产生消息；超过次数保留失败，不高频循环 |
| 实时通知丢失 | 模拟跳过 Pub/Sub 通知；即使没有后续新消息，Qt 周期对账能补拉遗漏；不要求用户手动刷新 |
| 乱序/重放 | 人工注入 seq 103 先于 101/102；触发缺口同步，Qt 只展示一次且连续 cursor 不提前跳跃 |
| 重连、路由竞争 | 停止 Node1，Qt 重连其他节点后同步；旧连接关闭不能删除新 route；后台任务能恢复；慢客户端队列超限不会阻塞别人 |
| 群聊/好友/文件 | 好友接受事务、群成员权限与加入边界、非成员访问拒绝、文件完整性/下载鉴权、MinIO 测试失败不伪造上传成功 |
| UI | Qt 真实启动登录、主窗、会话、消息、联系人、群及文件流程；长文本、窗口缩放、错误信息、空状态、离线/重连、适度圆角与一致样式 |
| 性能 | 测试前记录机器规格/节点数/负载/消息大小；建议 1、2、3 节点对比，开发目标两节点1000连接、100条/s、P95实时延迟≤300ms（只作目标，最终以实测修订） |

Go 每阶段执行 `gofmt`、`go test ./...`、`go vet ./...`、必要包 `go test -race`（环境支持时）、构建服务；Qt 使用 CMake configure/build 和 ctest，运行客户端并进行真实交互验收。集成测试须在隔离的数据库、Kafka topic/Redis 前缀或测试容器内进行；不破坏用户实际服务。建议写可重复的 Go 集成/WS 测试脚本，不要求人工界面承担所有后端断言。

## 13. 开发顺序、逐阶段 Git Commit 与验收门槛

**必须逐阶段实现、测试、提交。** 下面是推荐原子提交标签，允许一个阶段拆成多次有意义的 commit；严禁在全部写完后才做一次大提交。每次开始检查 git 状态；提交前 `gofmt`/相关测试、明确暂存本次文件、`git diff --cached --stat`、检查无真实配置和敏感数据。每阶段按 `AGENTS.md` 第 4 节在仓库外记录构建环境、执行的命令、实际结果、剩余/阻塞项及提交目的；不虚构测试通过。不要自动 push，不使用 force、不改写他人历史。

| 里程碑 | 实现内容（按任务拆分） | 必须验证 | 示例提交 |
|---|---|---|---|
| M0 工程基础 | Git/ignore、Go module、Cobra、配置、Logger、AppError、泛型 Response、基础 app+health、README、PROGRESS | 配置加载、错误链及响应单测，服务可启动 | `chore: initialize project and configuration`；`feat: add unified errors and responses` |
| M1 基础持久化 | sql/init.sql、Model/Repository、MySQL/Redis 初始化、账号认证、JWT/session、用户查询 | 独立测试 DB 初始化，auth 与权限单测/集成 | `feat: implement persistence and account authentication` |
| M2 单节点业务+Qt 外壳 | 好友申请/接受、单聊会话、基础 Qt 登录/主窗/会话、HTTP 客户端、本地 SQLite | 两用户可登录且建会话，真实 Qt 程序启动，数据 UI 不是静态 mock | `feat: add contacts and conversations`；`feat: build Qt application shell` |
| M3 单节点 IM+持久化 | WS 协议、Hub、连接生命周期、发送事务/seq/幂等、Outbox 入库、Qt 发收/历史/去重 | 单节点实时发收，重复请求/事务错误/慢连接测试；本阶段如直接推送只作明确临时路径，M4 切换统一 Kafka 路径，禁止双路重复推送 | `feat: implement websocket messaging and durable send` |
| M4 多节点与事件流 | Redis route TTL/conn_id、Kafka producer/consumer、Outbox Worker、Pub/Sub 定向通知、Nginx，节点恢复 | node1/node2 的真实互发；重试和旧路由竞争；不靠单节点内存 | `feat: add distributed routing and kafka outbox`；`chore: add multi-node deployment` |
| M5 消息可靠性+Qt 同步 | 4 种 SyncManager 触发、ACK 游标、未读、补拉、网络重连、失败重试、SQLite 连续游标 | 停 Kafka/漏通知/乱序/重复/重连后，已提交消息最终可恢复；Qt 单测/集成通过 | `feat: implement incremental sync and message receipts` |
| M6 群组与好友完善 | 群创建/邀请/退出/角色、群消息、好友状态、UI 列表/管理 | 群组成员权限、seq 边界、不同节点群聊、读未读符合设计 | `feat: support groups and contact management` |
| M7 MinIO 与界面完善 | MinIO 封装、附件上传/鉴权下载/绑定、图片/文件 UI、状态及交互、样式一致 | 隔离 MinIO 集成、文件摘要、越权拒绝；实际 Qt 查看 UI/操作 | `feat: integrate minio attachments`；`style: refine Qt chat experience` |
| M8 完整交付 | 端到端集成、防越权/限流、故障测试、压测、文档、清理无用代码 | 全部 build/test 可重跑；README 记录实际结果，已知限制写明；不伪造生产级 HA | `test: verify distributed messaging and recovery`；`docs: finalize setup and verification` |

如果环境缺少 Qt/CMake 或用户自建 MinIO 参数，不可以把界面或 MinIO 测试标成完成；允许先完成可验证的单元/后端逻辑，记录阻塞，并在后续补跑。测试依赖可使用隔离本地容器或 mock 进行单元测试，但是最终双节点/真实 Qt/P1 文件流必须有真实端到端验证才能标记完成。若仓库已有阶段成果，先检查它和既有提交，按实际差距继续，不能重复重写。

## 14. 最终交付清单（Agent 自查）

- [ ] `go run . server` 从单一 `config.yaml` 启动，数据库通过 `sql/init.sql` 初始化；双节点 Docker/Nginx 示例可启动。
- [ ] API/DTO/Mapper/Response/Error/Logger/Config 等分层符合本规格，无额外 migrate/version 命令、无多环境 config、无其他 MQ。
- [ ] MySQL 数据字典落到实际表、索引及约束；消息发送事务、Outbox 重试、Kafka offset、Redis conn_id 路由和客户端 ACK 具备实测或明确失败记录。
- [ ] Qt 具备四种同步触发、SQLite 连续游标与待发送、去重和断线恢复；主窗整体简洁美观、控件圆角克制、UI 真实可交互。
- [ ] MinIO 用用户自建服务配置，相关测试隔离，访问控制检查通过；敏感配置没进入 Git。
- [ ] `README.md` 提供依赖安装/配置/SQL/服务与 Qt 构建命令、接口和多节点演示步骤、测试及已知限制。阶段状态持续记录在仓库外的本地进度文件中。
- [ ] `git log` 存在逐步、可追踪的功能提交；没有自动 push 或修改用户旧历史。最终交付说明实际完成项、未完成/阻塞和重要实现决策，不伪造结果。

**实施指令：** 先阅读本文件与 `AGENTS.md`，再执行 M0；完成每个里程碑的代码、测试和本地 Git 提交，按顺序持续推进。若方案需重大变更先与项目所有者确认，日常实现选择由 Agent 自主处理并记录，不因能自行合理决定的细节反复询问。
