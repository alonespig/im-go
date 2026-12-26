# GoIM 服务端架构与数据库设计

GoIM 是一个用 Go 开发的分布式即时通信系统，提供好友私聊和群聊两种聊天方式。用户注册后可以搜索账号、发送好友申请，也可以建群、邀请成员和设置管理员。目前每个群最多容纳 100 人。

单聊和群聊都支持文字、图片和文件。登录后，用户可以在会话列表里看到最近联系的人和群、最后一条消息以及未读数。离线期间的消息保存在会话历史里，再次上线时可以补齐。

服务端可以只运行一个实例，也可以在多台机器上运行同一份程序。各节点共享账号、好友关系和聊天记录，分别维护自己的 WebSocket 连接。两个人即使连到不同的节点，也能实时收发消息。

[服务端架构](#1-服务端架构) · [数据库设计](#2-数据库设计) · [消息写入](#3-消息写入) · [Outbox](#4-outbox-与数据库事务) · [Kafka](#5-kafka-事件分发) · [在线推送](#6-在线推送与连接管理) · [历史与回执](#7-历史查询与消息回执) · [验证记录](#8-故障排查与验证记录)

## 1. 服务端架构

[部署示例](../deploy/compose.yaml)中，Nginx 为两个 Go 节点提供统一入口。注册登录、好友和群组管理、历史查询、文件上传下载使用 HTTP 接口 `/api/v1`。发送消息、实时推送和回执使用 WebSocket 长连接 `/ws`。

```mermaid
flowchart TB
    U["用户请求"] --> N["Nginx"]
    N -->|HTTP 或 WebSocket| A["Go 节点 01"]
    N -->|HTTP 或 WebSocket| B["Go 节点 02"]
    subgraph Nodes["相同的 Go 程序"]
        A
        B
    end
    Nodes --> M[("MySQL<br/>账号、关系、聊天记录")]
    Nodes --> R[("Redis<br/>连接路由、节点通知")]
    Nodes --> K["Kafka<br/>消息创建事件"]
    Nodes --> F[("自建 MinIO<br/>图片和文件")]
```

用户可以在节点 01 登录，随后由节点 02 处理会话列表请求。两个节点使用同一套 JWT 签名密钥，也能查到同一份登录记录。WebSocket 则由 Nginx 在建立连接时按 `least_conn` 选择节点，一旦握手完成，后续收发都沿用这条连接。

跨节点聊天时，发送消息的节点负责把消息写入 MySQL。后台任务通过 Kafka 分配推送工作，再根据 Redis 里的在线记录找到接收方所在的节点，由它把消息写进接收方的 WebSocket。接收方离线时跳过实时推送，聊天记录照常保存。

### 节点内部的模块划分

GoIM 采用模块化单体架构。账号、好友、会话、消息和文件各自有独立的业务代码，部署时编译成一个可执行文件。以发送文件为例，消息服务可以在同一笔数据库事务里校验附件、保存消息和更新会话，不需要在几个服务之间协调提交。

| 目录 | 职责 | 主要实现 |
| --- | --- | --- |
| [cmd](../server/cmd/server.go)、[internal/app](../server/internal/app/app.go) | 读取配置、创建共享连接池，启动和关闭节点 | Cobra、Viper、Zap |
| [internal/api](../server/internal/api/router/router.go) | 注册 HTTP 路由，处理鉴权、限流、参数校验和 WebSocket 握手 | Gin、Gorilla WebSocket、JWT |
| [internal/service](../server/internal/service) | 执行好友、群组、消息与文件的业务规则，决定事务范围 | 依赖仓储接口 |
| [internal/repository](../server/internal/repository)、[internal/model](../server/internal/model) | 查询和更新业务表，封装行锁、索引查询和事务 | GORM、MySQL |
| [internal/im](../server/internal/im) | 管理本机连接，维护用户到节点的路由 | Hub、go-redis |
| [internal/worker](../server/internal/worker) | 扫描待发布事件、消费 Kafka 记录、通知在线节点 | kafka-go、Redis Pub/Sub |

## 2. 数据库设计

单聊和群聊共用一套会话表。每个会话有自己的成员列表和消息序列。在一个 100 人的群里发一条消息，`messages` 只增加一行。100 个成员各自读到了哪里，则分别记在 `conversation_members` 里。

[建表脚本](../server/sql/init.sql)共定义 10 张 InnoDB 表，使用 MySQL 8 和 `utf8mb4`。数字主键使用 `BIGINT UNSIGNED`，会话序号使用 `BIGINT`，时间统一按 UTC 保存到毫秒。

下图列出主要表关系，省略了部分指向用户表的外键。比如从 `conversations` 看过去，一个会话可以有多条消息，只有单聊才会有一条 `direct_pairs` 记录。

```mermaid
erDiagram
    users ||--o{ user_sessions : "登录"
    users ||--o{ friend_requests : "发起申请"
    users ||--o{ friendships : "user_low_id"
    users ||--o{ conversation_members : "参加会话"
    conversations ||--o{ conversation_members : "包含成员"
    conversations ||--o| direct_pairs : "单聊对应用户对"
    conversations ||--o{ messages : "包含消息"
    messages ||--|| message_outbox : "创建时写入"
    messages |o--o{ attachments : "绑定附件"
```

### 2.1 账号和登录记录

| 表 | 一行代表什么 | 主要字段与约束 |
| --- | --- | --- |
| `users` | 一个账号 | `id` 主键，`username` 唯一。另存 `password_hash`、`nickname`、`avatar_key`、`status` |
| `user_sessions` | 一次登录 | `id` 主键，`user_id` 关联账号。`refresh_hash` 唯一，`device_id`、`expires_at`、`revoked_at` 记录设备和有效期 |

这两张表把账号的生命周期和一次登录分开。注销时，服务端撤销对应的登录记录，用户资料和聊天记录保持不变。禁用账号则会影响这个账号下的所有登录。

密码用 bcrypt 保存哈希。登录后签发的 JWT 带有用户 ID 和登录记录 ID，鉴权时还会核对账号状态和登录记录。刷新令牌只在数据库里保存 SHA-256 摘要，每次刷新都会替换旧摘要。一个账号可以留下多条登录记录，当前的 WebSocket 路由只保留一条。

### 2.2 好友申请、好友关系与单聊

用户 8 向用户 3 发起好友申请，用户 3 同意，随后两人第一次打开私聊。三个动作分别产生不同的数据。下文的用户、会话和消息编号均为示例。

| 表 | 示例记录 | 用途 |
| --- | --- | --- |
| `friend_requests` | `requester_id=8, target_id=3, status=1` | 保留谁向谁发起了申请，以及处理结果 |
| `friendships` | `user_low_id=3, user_high_id=8` | 表示两人目前是好友 |
| `direct_pairs` | `user_low_id=3, user_high_id=8, conversation_id=17` | 两人再次打开私聊时，找到原来的会话 17 |

好友申请有方向。每次申请都有独立的 `id`，`status` 的 0、1、2、3 分别表示待处理、已接受、已拒绝和已取消。只有申请人可以取消，只有接收人可以接受或拒绝。

申请表里的 `pending_pair` 是 MySQL 生成列。两人同时向对方发申请，无论谁先发，待处理记录的值都是 `3:8`。唯一索引只允许其中一条写入。处理结束后该字段变为 `NULL`，过去的申请可以保留，也不会挡住以后重新申请。

好友关系是双向的。用户 3 接受申请时，服务端锁住申请记录，在同一事务内更新申请状态并插入好友关系。`friendships` 以 `(user_low_id, user_high_id)` 为联合主键，小 ID 固定放在前面，双方共用 `(3, 8)` 这一行。查好友列表时，用户 8 既可能在第一列，也可能在第二列，所以表上还有一个反向索引 `(user_high_id, user_low_id)`。

第一次建立单聊时，服务端在一笔事务里创建会话、写入 `direct_pairs`，再插入两条成员记录。用户对是映射表的联合主键，`conversation_id` 也唯一。两人同时发起单聊时，发生唯一键冲突的一方回滚后查询已经建好的会话。

解除好友关系只删除 `friendships` 中的记录。原来的会话、成员和消息仍然保留，所以双方可以查看历史。发送新的单聊消息时需要重新检查好友关系。两人重新成为好友后，仍可沿用会话 17。

### 2.3 会话和成员

`conversations` 以 `id` 为主键，`type=1` 表示单聊，`type=2` 表示群聊。群名、群头像的对象键和群主 ID 直接存在会话表里。单聊的名称和头像取自对方的用户资料，所以同一条私聊记录在双方的会话列表里会显示不同的名字。

| id | type | name | owner_id | next_seq | last_message_id |
| --- | --- | --- | --- | --- | --- |
| 17 | 1 | NULL | NULL | 6 | 8970 |
| 42 | 2 | 项目组 | 3 | 104 | 9005 |

`next_seq` 是下一条消息可用的序号，新会话从 1 开始。上表中，私聊已有 5 条消息，项目组有 103 条。`last_message_id` 和 `last_message_at` 供会话列表读取最后一条消息和排序。消息表已有指向会话表的外键，建表时没有再给 `last_message_id` 加反向外键，发送事务负责维护它。

`conversation_members` 存放每个人在会话中的状态，联合主键为 `(conversation_id, user_id)`。以下是项目组的三条成员记录。

| conversation_id | user_id | role | joined_seq | left_seq | last_delivered_seq | last_read_seq |
| --- | --- | --- | --- | --- | --- | --- |
| 42 | 3 | 2 | 0 | NULL | 103 | 103 |
| 42 | 8 | 0 | 98 | NULL | 103 | 100 |
| 42 | 12 | 0 | 20 | 95 | 91 | 90 |

- 用户 3 是群主，已读到第 103 条。角色值 0、1、2 分别表示普通成员、管理员和群主。群主和管理员可以邀请成员，管理员只能移除普通成员。
- 用户 8 在第 98 条消息之后入群，能从第 99 条开始查历史。设备已报告收到第 103 条，用户只读到第 100 条。
- 用户 12 在第 95 条消息之后退群。`left_seq` 有值，说明已经离开，不能再查询该群历史。重新加入时会更新原成员行，重设加入边界和回执进度。

这张表有两种常用查法。发群消息时，按 `conversation_id` 找当前成员，可以利用联合主键的第一列。用户登录后，查询方向反过来，要按 `user_id` 找出 `left_seq IS NULL` 的所有会话，因此另建了索引 `(user_id, left_seq, conversation_id)`。

### 2.4 消息、附件与发布记录

`messages` 按会话保存历史。消息类型 `msg_type` 决定如何解释 JSON 字段 `content`。1 是文字，2 是图片，3 是文件，4 留给系统消息。下面是项目组最后三条消息，省略了客户端生成的 UUID 和时间。

| id | conversation_id | sender_id | seq | msg_type | content |
| --- | --- | --- | --- | --- | --- |
| 9001 | 42 | 3 | 101 | 1 | `{"text":"会议改到周五上午十点。"}` |
| 9003 | 42 | 8 | 102 | 1 | `{"text":"我把议程发群里。"}` |
| 9005 | 42 | 8 | 103 | 3 | `{"attachment_id":"71"}` |

消息 ID 在整张表里分配，其他会话也在写入，因此 9001 后面跟着 9003 很正常。判断历史有没有缺失要看同一会话的 `seq`。表中 101、102、103 连续，三条消息都在。

| 表 | 关键字段 | 设计用途 |
| --- | --- | --- |
| `messages` | `id` 主键，`(conversation_id, seq)` 和 `(sender_id, client_msg_id)` 分别唯一 | 前者保证会话内序号唯一，支持按序翻页。后者防止同一发送者重试时写入两条消息 |
| `attachments` | `id` 主键，`object_key` 唯一，`uploader_id`、`message_id`、`status` 记录归属 | 附件 71 上传时还没有消息 ID，发出后才绑定到 9005。文件名、类型、大小和摘要存表里，文件内容存自建 MinIO |
| `message_outbox` | `event_id` 为 UUID 主键，`message_id` 唯一，另存 `conversation_id`、`event_type`、`payload` 和发布状态 | 每条新消息对应一个待发布事件。消息 9001 重试发布时仍用原来的事件 ID |

### 2.5 一条会话摘要的数据来源

用户 8 登录后，`GET /api/v1/conversations` 返回的“项目组”摘要由四张表拼成。会话名来自 `conversations.name`，最后一条消息来自 `messages.id=9005`，文件名来自 `attachments.id=71`，已读位置来自 `conversation_members` 中的 `(42, 8)`。

用户 8 已读到 100，群里最新序号是 103。后面三条中有两条是他自己发的，因此这个群显示 **1 条未读**。按上面的样例数据，未读统计可以简化成下面的查询。

```sql
SELECT COUNT(*) AS unread_count
FROM messages
WHERE conversation_id = 42
  AND seq > 100
  AND sender_id <> 8;
```

实际实现用 `max(joined_seq, last_read_seq)` 作为下界。[会话列表查询](../server/internal/repository/conversation.go)批量读取会话、最后一条消息和单聊对方的资料，再按会话分别统计未读数。用户参加的会话越多，查询列表时执行的计数查询也越多。

## 3. 消息写入

项目组第 101 条消息由用户 3 发出。下面是发送方通过 WebSocket 提交的请求。数据库 ID 和会话序号在协议中使用十进制字符串。

```json
{
  "v": 1,
  "type": "message.send",
  "request_id": "r-1",
  "data": {
    "conversation_id": "42",
    "client_msg_id": "550e8400-e29b-41d4-a716-446655440000",
    "msg_type": "text",
    "content": {"text": "会议改到周五上午十点。"}
  }
}
```

请求里没有 `sender_id` 和 `seq`。前者取自已认证的连接，后者由 [MessageService.Send](../server/internal/service/message.go) 在事务中分配。消息通过校验后，服务端按下面的顺序处理。

```mermaid
flowchart TD
    A["锁定会话 42，检查发送权限"] -->|通过| B{"该发送者用过这个 UUID 吗？"}
    A -->|拒绝| X["回滚，返回权限错误"]
    B -->|用过| C{"会话、类型和内容都相同？"}
    C -->|相同| D["返回原消息 ID 和序号"]
    C -->|不同| E["返回冲突码 15001"]
    B -->|首次发送| F["读取 next_seq，写入消息"]
    F --> G["按需绑定附件，更新会话，插入 Outbox"]
    G --> H["事务提交成功"]
    H --> I["回复 message.accepted"]
    H --> J["后台任务可以领取事件"]
```

### 3.1 并发写入与消息顺序

每次发送都用 `SELECT … FOR UPDATE` 锁住目标会话行。假设两个节点同时向项目组发消息，先拿到锁的事务读到 `next_seq=101`，写入消息 9001，把 `next_seq` 改成 102，并更新会话的最后一条消息和时间。它提交后，下一个事务才能取到 102。如果第一个事务回滚，101 仍然可用。

锁的范围是一个会话。项目组发送消息时，私聊 17 可以独立写入。代价是同一个群的写入需要排队，所以这段事务里不会等待 Kafka、MinIO 上传或网络推送。

[群成员变更](../server/internal/service/group.go)也锁同一条会话记录。入群和发送 101 同时发生时，如果入群先提交，新成员的 `joined_seq` 为 100，可以看到 101。如果发送先提交，入群边界就是 101，新成员从 102 开始读。即便 101 的推送延迟到入群之后，目标节点仍能依据这个序号判断可见性。

### 3.2 发送确认丢失后的重试

消息 9001 已经提交，但发送者在收到 `message.accepted` 前断了线。重新连接后，发送者可以换一个 `request_id` 来标记新请求，原来的 `client_msg_id` 则需要保留。只要当前仍有发送权限，且会话、类型和内容一致，服务端就返回原来的 9001 和 101，不再分配序号或创建发布事件。

两个不同的会话有各自的行锁，仍可能同时收到同一发送者使用相同 UUID 的请求。这种冲突由消息表的唯一索引拦截。写入失败的一方回滚后重查原记录，发现会话不同就返回冲突码 `15001`。

### 3.3 图片与文件

消息 9005 的 `content` 只有一个附件 ID。用户 8 在发这条消息前已经把文件上传到了 `POST /api/v1/files/upload`，这样传输文件时无需占用会话行锁。

[文件服务](../server/internal/service/file.go)检查文件内容和大小，计算 SHA-256，在 MySQL 中创建待上传记录，再用随机对象键写入自建 MinIO。图片上限 10 MiB，普通文件上限 20 MiB。上传完成后标记为 `ready`。如果标记失败，服务端尝试清理本次上传的对象和临时记录。

发送时，事务锁定附件 71，核对上传者为用户 8、状态为就绪且尚未绑定，然后写入 `message_id=9005` 并标记为 `bound`。绑定随消息一起提交或回滚。下载未绑定的就绪附件时只允许上传者访问。绑定后，服务端按消息所属会话检查成员资格和入群边界，再代理文件流。

## 4. Outbox 与数据库事务

### 4.1 MySQL 和 Kafka 之间的双写问题

如果发送代码只有“提交消息”和“发布 Kafka 事件”两步，进程在两步之间退出，重启后就难以判断哪些消息还需要发布。把两步换个顺序也有问题。

| 写入顺序 | 故障发生时 | 结果 |
| --- | --- | --- |
| 先提交 MySQL，再发 Kafka | 消息已提交，进程还没调用 Kafka 就退出 | 历史里有消息，消费端收不到事件，生产者也没有失败请求可重试 |
| 先发 Kafka，再提交 MySQL | Kafka 已确认，数据库事务回滚 | 消费者拿到一个不存在的消息 ID，当前分发器会因查不到消息而持续重试 |
| 在数据库事务内同步调用 Kafka | 等待 Kafka 时一直持有行锁，之后数据库提交失败 | 同一会话的后续写入被阻塞，数据库回滚也撤不回 Kafka 记录 |

GoIM 用事务性发件箱（Transactional Outbox）保存发布任务。写入消息 9001 的事务还会在 `message_outbox` 中插入一行，关联 `message_id=9001`，初始状态为 `pending`。插入失败，消息和会话更新一起回滚。插入成功并提交后，即使当前进程立即退出，其他节点也能查到这条待办。

**事务保证的是消息和发布任务一起落库。** 发送方收到成功确认时，Kafka 可能暂时不可用，接收方也可能离线。此时有权限的成员已经能从历史接口读到 9001。

### 4.2 发布任务单独建表的原因

在 `messages` 里加发布状态也能保留任务。分表主要是因为访问方式不同。读聊天记录通常按会话和序号查一段历史，Worker 要跨会话找出所有到期任务，失败后还得多次更新计数和时间。

| Outbox 索引 | 对应操作 |
| --- | --- |
| 主键 `event_id` | 定位一次消息创建事件，重试时沿用原 ID |
| 唯一索引 `message_id` | 每条消息只创建一条发布任务，群人数不影响任务条数 |
| `(status, next_retry_at)` | 找出已经到执行时间的待发布记录 |
| `(status, lease_until)` | 找出已被领取、租约却已到期的记录 |

重试期间只更新任务表。代价是每条消息都多写一行，已经发布的记录也会占用空间。

### 4.3 多节点领取、超时接管与重试

```mermaid
flowchart TD
    A["0 待发布"] -->|到达执行时间| B["短事务领取并生成 claim_token"]
    B --> C["1 发布中，租约 30 秒"]
    C -->|到期仍未完成| B
    C -->|事件有效| D{"Kafka 确认写入？"}
    C -->|事件格式错误| F["3 失败，保留记录"]
    D -->|是，按领取标识回写| E["2 已发布"]
    D -->|发布失败| G{"领取次数达到 11 次？"}
    G -->|是| F
    G -->|否| H["设置下次重试时间，释放租约"]
    H --> A
```

每个节点都运行一个 [Outbox Worker](../server/internal/worker/outbox.go)。它用一个短事务[领取任务](../server/internal/repository/outbox.go)，在 `READ COMMITTED` 下执行 `FOR UPDATE SKIP LOCKED`，跳过其他节点正在锁定的行，一次最多领取 32 条。写完领取标识、租约和尝试次数就提交，随后逐条发送到 Kafka。

假设节点 01 领取任务后长时间停顿。30 秒租约到期，节点 02 可以重新领取，同一行的 `claim_token` 由 A 换成 B。等节点 01 恢复，它仍拿着 A 回写，更新不到这行数据。这样旧进程就无法覆盖新进程的处理结果。

如果节点 01 在停顿前已经发出了事件，只差回写数据库，节点 02 仍有可能再发一遍。两次发布会带相同的 `event_id`。分发器只读消息，所以可能重复推送，聊天记录仍然只有一条。

发布失败后，重试间隔依次为 1、2、4、8、16、32、60 秒，之后保持 60 秒的基准，另加最多 25% 随机延迟。每次领取都会增加 `attempts`，包括租约接管。发布失败时若已达到 11 次，任务保留为 `failed`，停止自动重试。

当前 Worker 每轮结束后等待约 1 秒，新消息可能刚好错过一次扫描。批内又是逐条同步发布，前几条持续超时时，排在后面的任务甚至可能还没开始发布就已过租约。这两点都会影响推送延迟。

## 5. Kafka 事件分发

### 5.1 发布和分发各自记录进度

Outbox Worker 也可以直接查成员和路由，再向 Redis 发通知。单聊时少一次网络转发，群聊时一个 Worker 可能要查 100 次路由才能处理完一条消息。一旦 Redis 变慢，待处理任务就直接积压在业务数据库里。

GoIM 把这部分工作交给 Kafka 消费者。Worker 发布一条事件，收到 Kafka 确认后就能把 Outbox 标记为已发布。消费者再查成员和路由。分发速度跟不上时，只要 Kafka 仍能接收事件，发布就可以继续。相应地，排查延迟也得分别看 MySQL 中还有多少事件没发出去，以及消费组落后了多少。

[配置模板](../server/config.example.yaml)中，所有会话共用主题 `im.message.created`。消息 9001 对应的 Kafka 记录以会话 ID 的字符串 `"42"` 为 Key，Value 如下。

```json
{
  "version": 1,
  "event_id": "e369dff0-37c3-40b4-9923-7eb31a8a708e",
  "event_type": "message.created",
  "message_id": "9001",
  "conversation_id": "42",
  "seq": "101",
  "created_at": "2026-12-26T10:00:00Z"
}
```

正文保留在 MySQL，事件里只有定位消息所需的信息。接收人名单和节点地址也没有写进事件。消息等待分发期间可能有人退群，或者断线后连到了另一台服务器，消费时才查这些数据更合适。代价是消费节点和目标节点都要访问 MySQL。

### 5.2 分区键和消费组

同一主题可以有多个分区，每个分区独立追加记录。生产者用 `kafka-go.Hash` 对会话 ID 做哈希。只要分区数和算法不变，同一会话的事件就进入同一分区。这样，群里不同成员的发言可以交给同一个消费者处理。若改用发送者 ID 做键，同一个群的消息就可能分散到不同分区。

部署示例将新主题的默认分区数设为 6。下图的会话映射使用项目依赖的 `kafka-go v0.4.49` 计算。假设消费组 `im-dispatch-v1` 有 A、B 两个消费者，Range 策略给每人分配三个分区。

```mermaid
flowchart LR
    C42["会话 42"] --> P5["分区 5"]
    C44["会话 44"] --> P5
    C43["会话 43"] --> P4["分区 4"]
    P5 --> B["消费者 B"]
    P4 --> B
    P3["分区 3"] --> B
    P012["分区 0、1、2"] --> A["消费者 A"]
    B --> D["查询在线成员的路由"]
    A --> D
    D --> N1["通知节点 01"]
    D --> N2["通知节点 02"]
```

每个 Go 节点启动一个消费者，所有节点共用一个消费组。如果每个节点独占一个组，各组就会各读一遍全部事件，重复查询同一批成员和路由。共用一组后，同一时刻一个分区只分配给组内一个消费者。它可以负责分发会话 42 的消息，即使该群的成员全都连接在别的节点上。

分区数也限制了消费并行度。在上面的部署里，增加到第 7 个节点，仍能分担 WebSocket 连接，但第 7 个消费者已经没有额外分区可接手。一个特别活跃的群也会占用同一分区里其他会话的处理时间。

### 5.3 Kafka 的 offset 与会话的 seq

会话 42 的第 101 条消息先提交，但第一次发布失败。另一个 Worker 已经发出了 102。由于会话 44 也映射到分区 5，一段可能的分区日志如下，offset 为示例值。

| 分区内 offset | 会话 | 会话内 seq | 发布经过 |
| --- | --- | --- | --- |
| 800 | 42 | 102 | 后提交的消息先发布成功 |
| 801 | 44 | 7 | 另一个会话写入同一分区 |
| 802 | 42 | 101 | 发布重试成功 |
| 803 | 42 | 101 | 上次写入 Kafka 后未能回写 MySQL，租约接管后重复发布 |

消费者严格按 800 到 803 的顺序读取，会话 42 的到达顺序仍是 102、101、101。消费组用 offset 记录一个分区处理到了哪里。聊天记录要按会话内的 `seq` 排序，重复的 101 按消息 ID 合并。

### 5.4 消费失败与手动提交

[生产者](../server/internal/infrastructure/kafka/kafka.go)同步调用 `WriteMessages`，配置 `RequireAll`，等待当前同步副本确认，单次调用的上下文超时为 8 秒。开发环境只有一个 broker，因此没有多副本容灾能力。

消费端用 `FetchMessage` 取出记录，交给 [Dispatcher.Handle](../server/internal/worker/dispatcher.go) 处理，返回成功后才调用 `CommitMessages`。同一分区的消费进度只有一个。如果 800 还在重试就先提交 801，进程重启后可能跳过 800。当前实现让每个 Reader 串行处理，代价是一条持续报错的记录也能拖住该 Reader 负责的其他分区。

| 处理结果 | 消费者行为 |
| --- | --- |
| 成员没有在线路由 | 跳过该成员，继续处理其余成员 |
| 查 MySQL、读 Redis 路由或发布通知出错 | 等约 1 秒，重新处理这条事件。与 Outbox 的有限重试不同，这里会一直重试到成功或进程停止 |
| 事件格式非法，或会话 ID、序号与数据库记录冲突 | 记录错误并允许提交，避免坏数据一直阻塞消费 |
| 通知已发出，提交 offset 失败 | 消费循环返回错误，节点进入停机流程。提交未生效时，后续消费者可能再次处理这条记录 |

消费进度只精确到事件。一个百人群发到第 60 人时 Redis 出错，重试会重新遍历当前成员，前 59 人中已经收到通知的成员可能再次收到。服务端没有为每个接收人单独建立投递任务。

## 6. 在线推送与连接管理

Kafka 决定哪个节点处理事件，Redis 记录哪个节点持有用户的连接。以项目组成员 8 为例，分发器从 `im:route:8` 读取 `node_id`、`conn_id` 和 `session_id`。真正的 WebSocket 对象保存在对应节点的内存连接表 Hub 里。

```mermaid
flowchart TD
    A["消费事件，查询消息和当前成员"] --> B{"用户 8 有 Redis 路由？"}
    B -->|没有| C["跳过实时通知，等待同步"]
    B -->|有| D["发布到 im:notify:node-02"]
    D --> E["节点 02 按消息 ID 查库"]
    E --> F{"用户仍在群内且消息可见？"}
    F -->|否| G["忽略通知"]
    F -->|是| H{"Hub 中的连接 ID 匹配？"}
    H -->|否| G
    H -->|是| I["加入连接写队列，推送 message.push"]
```

Redis 通知只带消息、会话、序号、用户和连接的标识。目标节点重新核验成员身份和入群边界，以免把排队期间已经失去访问权限的消息发出去。当前按成员逐一发布，即使两名成员连在同一节点，也会向同一频道发两条通知。正常部署中，同节点聊天和跨节点聊天使用相同的分发路径。

### 重连时的路由竞争

用户 8 原本连在节点 01，连接 ID 为 A。网络中断后，旧连接还没超时，新连接 B 已经在节点 02 建立。此时若节点 01 退出清理时直接删除 `im:route:8`，节点 02 刚写进去的新路由也会消失。

GoIM 用 [Redis Lua 脚本](../server/internal/infrastructure/redis/routes.go)把检查和更新放在一次原子操作里。

1. 节点 02 写入 B 并取回旧路由，向 `im:kick:node-01` 通知关闭 A。
2. 节点 01 清理 A 时发现当前路由已经指向 B，保留新路由。A 也不能替 B 续租。
3. 如果关闭通知丢失，旧连接在处理业务帧前或定时复验时会发现路由已变更。若整个节点退出且没有新连接，旧路由会在租约到期后失效。

路由有效期 90 秒，每 30 秒续租一次。[WebSocket 处理器](../server/internal/api/handler/websocket.go)还会检查令牌、账号状态和登录记录。连接的写队列容量为 256，普通数据由一个写协程发送。[Hub](../server/internal/im/hub.go) 遇到队列已满的连接会将其关闭，避免其他用户等待这条慢连接。

## 7. 历史查询与消息回执

Redis Pub/Sub 不保留离线通知。[发布代码](../server/internal/infrastructure/redis/routes.go)只检查命令错误，目标节点暂时没有订阅者时，Kafka 消费位置仍可能推进。此时恢复消息靠的是历史查询。

| 信号 | 能确认的进度 |
| --- | --- |
| `message.accepted` | 服务端已提交消息，能返回消息 ID 和会话序号 |
| Kafka 写入确认 | broker 已接收事件 |
| 消费组提交 offset | 消费者已推进分区处理位置 |
| `message.delivered` | 接收方报告已连续保存到指定序号 |
| `message.read` | 阅读方报告已读到指定序号 |

假设某个成员已保存到 100，随后直接收到 102。下一次查询必须从 100 开始，才能补回 101。如果丢的是最后一条推送，之后一直无人发言，就没有跳号可供判断。登录、重连和周期对账时，可以通过 `GET /api/v1/conversations` 比较服务端的 `last_seq` 与本地连续进度。

```http
GET /api/v1/conversations/42/messages?after_seq=100&limit=2
```

项目组已有 103 条消息，第一页返回 101、102，`has_more=true`，`next_seq="102"`。下一页用 `after_seq=102` 取 103。先前推送过的 102 按消息 ID 合并。翻阅更早历史用 `before_seq`，两种参数互斥，页内均按序号升序。

成员报告“已读到 103”时，服务端只需更新这名成员的累计进度，无须给每条消息另写已读记录。数据库约束保证加入、已读和送达三个序号依次不减，业务层再校验最新序号上限。

```text
joined_seq <= last_read_seq <= last_delivered_seq <= next_seq - 1
```

落后的回执不会降低进度，已读可以同时推进送达。回执变更通过 Redis 转发 `receipt.changed`。服务端知道每个成员读到了哪里，无法从这两个累计值还原每条消息的具体阅读时间。

## 8. 故障排查与验证记录

假设发件人已收到 `message.accepted`，收件人一直没有收到推送。先记下 `message_id`、`conversation_id` 和 `seq`，用这三个值区分“还没发布”“还没消费”和“实时通知没到”。

| 观察结果 | 如何解释 | 下一步看哪里 |
| --- | --- | --- |
| Outbox 为 `pending` 或 `publishing` | 尚未确认发布完成，也可能已发出但未回写 | 检查 `attempts`、`next_retry_at`、`lease_until` 和对应 `event_id` 的发布日志 |
| Outbox 为 `failed` | 常规扫描不会再领取这条记录 | 区分格式错误和发布重试耗尽，确认历史查询能否取到原消息 |
| Outbox 为 `published`，消费组明显落后 | 事件已写进 Kafka，分发可能受阻 | 看目标分区消费位置和消费节点的数据库、Redis 错误日志 |
| 消费位置已越过该记录，用户仍没收到 | 可能离线、订阅中断、连接被替换，或消息已不可见 | 核对当时的节点和连接 ID、成员边界，再检查增量补拉结果 |

`/healthz` 表示进程存活。`/readyz` 检查运行标志和 MySQL、Redis 连通性。两者都不会执行一次完整的 Kafka 发布、消费和 WebSocket 推送。

### 测试覆盖范围

- [好友与单聊测试](../server/internal/repository/m2_integration_test.go) 覆盖好友申请和单聊创建事务。[群成员测试](../server/internal/repository/m6_integration_test.go) 覆盖角色权限和入群序号。[会话摘要测试](../server/internal/repository/m5_integration_test.go) 检查未读数和累计回执。
- [消息并发测试](../server/internal/repository/m3_integration_test.go) 检查会话序号、重复请求和 Outbox 对应关系。[领取测试](../server/internal/repository/m4_integration_test.go) 验证并发领取、租约接管和旧标识不能回写。
- [跨节点测试](../server/internal/app/m4_integration_test.go) 在同一进程里启动两个 App，通过 `auth.ready` 核对节点不同，再检查对端收到的推送。
- [独立进程恢复测试](../server/tests/e2e/distributed_recovery_test.go) 先让两个 Go 进程指向不可达的 Kafka，检查发送确认和待重试记录。随后停止两个进程，改用可用的 Kafka 重启，检查 Outbox 转为已发布，接收者能通过 HTTP 查询到消息。这项测试验证了发布任务能跨进程重启保留，未测量在线故障切换时间。

现有验收记录见 [验证报告](VERIFICATION.md) 第 3、4、8 节。开发拓扑中的 MySQL、Redis、Kafka 和 Nginx 均为单实例。当前尚无大规模连接数、吞吐量和 P95 延迟的实测结论。

**待验证的群聊预览权限。** 历史查询、推送和附件下载会检查入群序号。[会话摘要查询](../server/internal/repository/conversation.go)按最后一条消息 ID 取预览，[响应映射](../server/internal/api/mapper/user.go)直接填入 `last_message`。这条路径未见相同的入群序号过滤。新成员入群后、群里尚未发新消息时，摘要可能显示入群前的预览。

[编译与运行](../README.md#服务端构建) · [配置模板](../server/config.example.yaml) · [建表脚本](../server/sql/init.sql) · [HTTP 与 WebSocket 接口](API.md) · [Nginx 配置](../deploy/nginx.conf)
