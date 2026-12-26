# GoIM 服务端入门｜跟着一条消息读懂分布式即时通信

小周刚刚断网。小林发出「周五三点见」，很快就收到了服务端确认。十分钟后，小周重新上线，仍然能读到这句话。

**这十分钟里，消息存在哪里？小周重新上线时，哪台服务器知道该把消息发给他？**

这两个问题贯穿本文。读完后，你可以打开项目，找到决定「谁能发」「存在哪」「怎么推」「漏了怎么补」的代码，并用几行数据解释它们怎样配合。

> 适合会读简单 Go 代码、刚接触数据库或消息队列的读者。无需先启动任何服务。文中人物、编号、时间和报文均为教学示例。图使用 Mermaid，阅读器不支持时可以直接看图旁的文字和表格。

**阅读路线**　[先看全貌](#overview) → [读懂十张表](#schema) → [跟踪一次发送](#send) → [理解 Redis](#redis) → [理解 Kafka](#kafka) → [补历史与算未读](#history) → [理解附件](#files) → [读源码和做练习](#practice)

<a id="overview"></a>

## 1. 先把「保存消息」和「找到在线用户」分开

### 1.1 同一个 Go 程序，为什么要运行两份？

即时通信（IM）要求服务端能随时向在线用户发消息。用户建立 WebSocket 长连接以后，某个 Go 进程会一直持有这条连接。运行两份程序，就能让两个进程分别承担连接和业务请求。每个运行中的服务实例称为一个**节点**。

我们先看两人都在线时的情况，第 6 章再回到小周断网的那十分钟。假设小林连到了 `node-01`，小周连到了 `node-02`。这两个进程运行相同的代码，能访问同一套数据库，内存却彼此独立。节点 01 即使知道小周的用户 ID，也无法直接使用节点 02 内存中的连接。

```mermaid
flowchart TB
    L["小林 · 用户 7"] --> N["Nginx 统一入口"]
    Z["小周 · 用户 12"] --> N
    N -->|小林的长连接| A["node-01 · 本地 Hub 有用户 7"]
    N -->|小周的长连接| B["node-02 · 本地 Hub 有用户 12"]
    A --> S["两个节点共同使用的服务"]
    B --> S
    S --> D[("MySQL<br/>业务与消息")]
    S --> R[("Redis<br/>路由与通知")]
    S --> K["Kafka<br/>消息创建事件"]
    S --> M[("MinIO<br/>文件内容")]
```

图中的「共同使用的服务」表示共享关系。每个 Go 节点直接连接下方的各个组件。所有业务模块编译进同一个可执行文件，这种组织方式称为**模块化单体**。

| 读代码时想知道什么 | 去哪里找 | 这个例子里能找到什么 |
| --- | --- | --- |
| 新连接由谁接待？ | Nginx | 按 `least_conn` 选择活动连接较少的可用节点 |
| 小林说了什么？ | MySQL | 消息 905 的内容、发送人、所属会话 |
| 哪些消息还需要发布事件？ | MySQL 的 Outbox 表 | 消息 905 对应的待发布任务 |
| 哪个节点负责处理这次分发？ | Kafka 消费组 | 当前负责该记录所在分区的消费者 |
| 小周现在连在哪里？ | Redis | 用户 12 对应的节点和连接编号 |
| 谁能真正向这条连接写数据？ | 节点 02 进程内的 Hub | 用户 12 对应的连接对象和发送队列 |
| 聊天中传的 PDF 放在哪里？ | MinIO | 由对象键定位的文件字节 |

第一次读，只要记住这条顺序就够了。**先在 MySQL 保存消息和发布任务，再由后台把事件交给 Kafka。处理事件的节点查 Redis 找到小周，持有连接的节点负责推送。** 小周离线时，第一步保存的消息仍然可查。

### 1.2 HTTP 和 WebSocket 各做什么？

**HTTP** 适合一问一答。注册、登录、查询好友、创建会话、翻聊天记录和上传文件都使用 HTTP。Nginx 可以把不同请求交给不同节点处理。

**WebSocket** 允许双方沿着一条已建立的连接主动发送数据。首次访问 `/ws` 时通过 HTTP 握手升级协议，握手后这条连接一直通向选定的节点。小周无需每秒发送一次「有没有消息」的 HTTP 请求。

| 业务动作 | 项目中的入口 | 成功后得到什么 |
| --- | --- | --- |
| 登录 | `POST /api/v1/auth/login` | 用户资料和两种令牌 |
| 建立实时连接 | `GET /ws`，握手带 Bearer 令牌 | `auth.ready`，包含 `uid`、`node_id`、`conn_id` 和服务端时间 |
| 发送文字 | WebSocket 帧 `message.send` | 成功时返回 `message.accepted` |
| 收到实时消息 | WebSocket 帧 `message.push` | 一条消息及其会话序号 |
| 查看聊天列表 | `GET /api/v1/conversations` | 会话摘要、最新序号、已读位置和未读数 |
| 补齐历史 | `GET /api/v1/conversations/42/messages?after_seq=2` | 会话 42 中序号大于 2 的可见消息 |

想先看实现，可以打开 [Nginx 配置](../deploy/nginx.conf) 中的 `upstream` 和 `location /ws`，再看 [Gin 路由注册](../server/internal/api/router/router.go)。部署示例见 [Compose 文件](../deploy/compose.yaml)。

### 1.3 同一句话有好几个编号

小林是用户 7，小周是用户 12，两人的单聊是会话 42。两人之前说过两句话，今天的「周五三点见」排第三。

| 名称 | 示例值 | 它回答的问题 |
| --- | --- | --- |
| `user_id` | 7 或 12 | 这是谁？ |
| `session_id` | 61 | 小周用哪一次登录取得了身份？ |
| `conn_id` | B，文中用短名代替实际连接标识 | 这是小周的哪一次 WebSocket 连接？ |
| `conversation_id` | 42 | 在哪个聊天里说的？ |
| `request_id` | r-3 | 这份响应对应哪一次请求？ |
| `client_msg_id` | 发送前生成的 UUID，下文简称 U3 | 这次重试和上次发送是否属于同一条消息？ |
| `message_id` | 905 | MySQL 中具体是哪条消息？ |
| `seq` | 3 | 它在会话 42 里排第几？ |
| `event_id` | 发布任务的 UUID，下文简称 E3 | 后台正在发布哪一件事？ |

UUID 是一种用于标识单个对象的长编号，发送方在请求发出去之前就能生成。发送请求超时后可以换一个 `request_id` 重试，`client_msg_id` 要沿用原值。同一次登录也可以经历多次重连，此时 `session_id` 可以保持不变，`conn_id` 每次都会换。

<a id="schema"></a>

## 2. 从注册到聊天，十张表是怎样连起来的？

打开 [server/sql/init.sql](../server/sql/init.sql)，先找每个 `CREATE TABLE`，再看它的 `PRIMARY KEY` 和 `UNIQUE KEY`。读表时，先试着用一句话说出「这一行代表什么」。

- **主键**唯一定位一行。两个字段也可以一起当主键，例如「会话 42 中的用户 12」。
- **外键**要求引用的记录存在。例如，消息的 `sender_id` 必须指向一个已有用户。这个约束本身无法判断他有没有发言权限。
- **唯一索引**让数据库拒绝重复组合。两个节点几乎同时写入时，唯一性仍由同一套数据库检查。
- **普通索引**帮助数据库按常见条件找记录。联合索引的列顺序一般与查询从哪里开始找有关。
- **事务**把多次修改作为一个整体提交或回滚。例如，接受好友申请和建立好友关系必须一起成功。

下面的图按业务关系画出十张表。`||` 表示恰好一个，`o|` 表示零或一个，`o{` 表示零到多个。为了便于阅读，用户对的两端用一条线概括，完整外键以建表脚本为准。

```mermaid
erDiagram
    users ||--o{ user_sessions : "拥有登录记录"
    users ||--o{ friend_requests : "发出或收到申请"
    users ||--o{ friendships : "参与好友关系"
    users ||--o{ direct_pairs : "组成单聊用户对"
    conversations ||--o| direct_pairs : "单聊才有映射"
    users ||--o{ conversation_members : "加入会话"
    conversations ||--o{ conversation_members : "包含成员"
    conversations ||--o{ messages : "保存历史"
    users ||--o{ messages : "发送"
    messages ||--|| message_outbox : "同时创建发布任务"
    users ||--o{ attachments : "上传"
    messages o|--o{ attachments : "绑定文件"
```

图中的消息与 Outbox 一对一由发送事务和唯一索引共同实现。附件表的 `message_id` 可以为空，也没有唯一约束。当前发送协议每条图片或文件消息只接收一个 `attachment_id`。

**读字段时留意类型。** 主键 ID 通常用 `BIGINT UNSIGNED`，会话序号用 `BIGINT`。在 JSON 中，数据库 ID 与序号都用十进制字符串，例如 `"905"`，避免部分语言处理大整数时损失精度。历史消息里的类型使用数字枚举。表中时间按 UTC 保存，`DATETIME(3)` 精确到毫秒。

### 2.1 账号和登录记录｜users、user_sessions

小周注册一次，随后可能登录很多次。把个人资料和登录记录拆开后，可以单独结束某一次登录。

| 表 | 一行代表什么 | 关键字段和约束 |
| --- | --- | --- |
| `users` | 一个账号 | `id` 主键，`username` 唯一，`nickname` 用于显示，`password_hash` 保存 bcrypt 哈希，`avatar_key` 定位头像，`status` 为 1 表示正常 |
| `user_sessions` | 一次登录 | `id` 为会话凭证中的 `sid`，`user_id` 指向账号，另存 `device_id`、唯一的 `refresh_hash`、`expires_at` 和 `revoked_at` |

**这里有两种容易混淆的「会话」。** `user_sessions` 表示登录授权，比如「小周这次登录还有效吗」。`conversations` 表示聊天，比如「小林和小周在哪个对话里交流」。退出登录会吊销登录记录，聊天记录继续存在。

1. 注册时，服务端规范化用户名，对密码做 bcrypt 哈希，校验必填头像并写入 MinIO，再将用户信息保存到 `users`。
2. 登录时，服务端校验密码和用户状态，创建 `user_sessions` 记录，签发访问令牌与刷新令牌。
3. 访问令牌使用 JWT。`uid=12`、`sid=61` 表示用户 12 的第 61 号登录记录，`exp` 表示访问令牌到期时间。服务端验证签名和时间，还会查登录记录与账号状态。
4. 刷新令牌是一段随机值。数据库只保存其 SHA-256 摘要。刷新成功后轮换摘要，旧值无法再次刷新。项目中刷新令牌有效期为 7 天。
5. 登出时填写 `revoked_at`，并尝试通知对应实时连接关闭。重新认证时，服务端能查到该登录记录已被吊销。

**为什么验证了 JWT 还要查库？** 假设 JWT 明天才到期，小周现在就退出了。签名仍能验证通过，`revoked_at` 让服务端知道这次登录已经结束。

源码入口：[认证业务](../server/internal/service/auth.go) · [JWT 字段](../server/pkg/jwt/jwt.go) · [密码和刷新令牌](../server/pkg/utils/password.go)

### 2.2 好友申请和好友关系｜friend_requests、friendships

小林向小周发出申请，申请表保存「谁向谁提出了请求」。小周接受后，好友表保存「两人现在是好友」。

| 时刻 | `friend_requests` 的一行 | `friendships` 的一行 |
| --- | --- | --- |
| 发出申请 | `requester_id=7, target_id=12, status=0` | 暂无 |
| 小周接受 | 同一行变为 `status=1` | 新增 `(7,12)` |
| 后来解除好友 | 旧申请仍能表达当时的处理结果 | 删除 `(7,12)` |

申请还可以变成 `2` 拒绝或 `3` 取消。接收人可以接受或拒绝，申请人可以取消。处理申请时先锁定该行，检查它仍处于待处理状态，再执行相应操作。

**为什么好友表只有一行？** 申请有方向，好友关系是双向的。无论谁先发起，小 ID 总放在 `user_low_id`，大 ID 放在 `user_high_id`。联合主键 `(7,12)` 配合 `low < high` 约束，避免出现两份互相矛盾的关系。

**双方同时申请怎么办？** `friend_requests.pending_pair` 是 MySQL 自动计算的生成列。读下面这张表时，最后一列是数据库算出来的。

| 申请人 | 接收人 | 状态 | `pending_pair` |
| ---: | ---: | --- | --- |
| 7 | 12 | 待处理 | `7:12` |
| 12 | 7 | 待处理 | `7:12`，与上一行冲突 |
| 7 | 12 | 已接受 | `NULL` |
| 12 | 7 | 已取消 | `NULL` |

唯一索引限制同一对用户只能有一个待处理申请。MySQL 的唯一索引允许多个 `NULL`，所以以前已经处理过的申请可以保留。

**索引练习。** 小周的 ID 是 12。他与 7 是好友，也与 19 是好友。下面的只读查询应该返回 7 和 19，顺序没有要求。

```sql
SELECT user_high_id AS friend_id
FROM friendships WHERE user_low_id = 12
UNION ALL
SELECT user_low_id AS friend_id
FROM friendships WHERE user_high_id = 12;
```

第一段从联合主键的第一列查，第二段可以从反向索引 `(user_high_id, user_low_id)` 的第一列查。任意一对好友只存一行，所以两段结果不会因同一对用户而重复。

源码入口：[好友业务](../server/internal/service/friend.go) · [好友仓储](../server/internal/repository/friend.go)

### 2.3 聊天本身、单聊映射和成员｜conversations、direct_pairs、conversation_members

两人成为好友后，小林调用 `POST /api/v1/conversations/direct`，请求体为 `{"peer_user_id":"12"}`。首次创建单聊时，服务端在同一事务里写入 **1 条会话、1 条用户对映射、2 条成员记录**。

| 表 | 示例数据，省略时间等列 | 用途 |
| --- | --- | --- |
| `conversations` | `id=42, type=1, next_seq=1` | 聊天公共信息，下一条消息从 1 开始 |
| `direct_pairs` | `user_low_id=7, user_high_id=12, conversation_id=42` | 根据两个人找回同一个单聊 |
| `conversation_members` | `conversation_id=42, user_id=7, last_read_seq=0` | 小林在这段聊天里的个人进度 |
| `conversation_members` | `conversation_id=42, user_id=12, last_read_seq=0` | 小周在这段聊天里的个人进度 |

`direct_pairs` 的用户对是主键，`conversation_id` 另有唯一索引。小周从反方向打开聊天时，同样会找到 42。解除好友后，原会话仍可保留历史，下一次发送单聊消息时服务端会重新检查好友关系。

群聊同样使用 `conversations`，`type=2`，另有 `name`、`owner_id` 和可选 `avatar_key`。群里可以有许多人，没有对应的 `direct_pairs` 记录。普通成员、管理员、群主的 `role` 分别为 0、1、2。当前群上限为 100 人，邀请时检查被邀请人和实际邀请人之间的好友关系。

**为什么把已读进度放在成员表？** 同一条群消息，有人已读，有人离线。把进度放在 `(conversation_id, user_id)` 这对主键上，每人就能独立更新自己的位置。

| 成员字段 | 读法 |
| --- | --- |
| `joined_seq` | 入群时已经存在的最后一个序号，历史从它的下一条开始 |
| `left_seq` | `NULL` 表示仍在会话中，离开时记录当时的最后序号 |
| `last_delivered_seq` | 该成员报告已经连续收到的位置 |
| `last_read_seq` | 该成员报告已经读到的位置 |
| `mute` | 表结构中的免打扰标记，与成员资格分开 |

举个群聊例子。群 88 已有 4 条消息，小夏此时加入。服务端将她的 `joined_seq`、已送达和已读位置都初始化为 4。

```text
群 88 的 seq       1     2     3     4   │   5     6     7
小夏的历史范围      ──── 加入之前 ────    │   └── 可以读取 ──┘
                                        ↑
                                  joined_seq = 4
```

入群和发送消息都会锁定同一行会话记录。如果第 5 条先提交，小夏加入时边界就变成 5。如果小夏先加入，她可以读取第 5 条。退群后当前成员检查不再通过，重新加入时服务端会重设边界。

源码入口：[单聊创建](../server/internal/service/conversation.go) · [群成员管理](../server/internal/service/group.go) · [会话仓储](../server/internal/repository/conversation.go)

### 2.4 消息、发布任务和附件｜messages、message_outbox、attachments

最后三张表分别回答「说了什么」「还要分发什么」「引用了哪个文件」。

| 表 | 一行代表什么 | 关键字段 |
| --- | --- | --- |
| `messages` | 一条聊天消息 | `id`、`conversation_id`、`sender_id`、`client_msg_id`、`seq`、`msg_type`、`content`、`created_at` |
| `message_outbox` | 一条消息的发布任务 | `event_id` 主键，`message_id` 唯一，另存 `conversation_id`、`event_type`、`payload`、状态与重试信息 |
| `attachments` | 一个上传文件的元数据 | `id`、`uploader_id`、可空的 `message_id`、唯一 `object_key`、`file_name`、`mime`、`size_bytes`、`sha256` 和状态 |

`messages.msg_type` 的 1、2、3、4 分别表示文字、图片、文件、系统消息。普通发送请求只支持前三种。正文使用 JSON，文字可以是 `{"text":"周五三点见"}`，文件可以是 `{"attachment_id":"71"}`。

来看看消息表的一小段数据。为了读起来方便，下表用短名代替 UUID。

| `id` | `conversation_id` | `sender_id` | `client_msg_id` | `seq` | 文字 |
| ---: | ---: | ---: | --- | ---: | --- |
| 901 | 42 | 7 | U1 | 1 | 周五有空吗？ |
| 902 | 42 | 12 | U2 | 2 | 下午有空。 |
| 903 | 88 | 19 | U8 | 5 | 资料收到了。 |
| 904 | 88 | 12 | U9 | 6 | 我来整理。 |
| 905 | 42 | 7 | U3 | 3 | 周五三点见。 |

**小周看到 902 后直接看到 905，漏消息了吗？** 看会话 42 的 `seq`，它们依次是 1、2、3，记录完整。903 和 904 属于另一个群。即使两条消息的时间戳恰好相同，会话内也有明确顺序。

| 唯一索引 | 解决的问题 |
| --- | --- |
| `messages(sender_id, client_msg_id)` | 用户 7 的 U3 重试多次，只保存一条 |
| `messages(conversation_id, seq)` | 会话 42 中只有一条第 3 号消息 |
| `message_outbox(message_id)` | 消息 905 最多对应一条发布任务，重试复用这条任务 |

到这里，十张表已经串起来了。接下来先看 905 怎样写入，再看它怎样抵达小周的连接。

<a id="send"></a>

## 3. 发送一次，数据库里发生了什么？

### 3.1 从请求到事务

把时间拨回到消息 905 写入前。会话 42 已经有两条消息，`next_seq=3`。小林通过 WebSocket 发出一个 JSON 数据包。

```json
{
  "v": 1,
  "type": "message.send",
  "request_id": "r-3",
  "data": {
    "client_msg_id": "a311bdb8-d3a5-4693-90e4-d1a8a53bd543",
    "conversation_id": "42",
    "msg_type": "text",
    "content": {"text": "周五三点见。"}
  }
}
```

请求里没有 `sender_id`。服务端从已经认证的连接取得用户 7 的身份。WebSocket 处理器解析数据，把 `"text"` 转成内部类型 1，交给 `MessageService.Send`。文字正文最多 8 KiB，长度按 UTF-8 字节计算。

```mermaid
flowchart TD
    A["解析请求并校验内容"] --> B["开始 MySQL 事务，锁定会话 42"]
    B --> C{"当前成员且有发送权限？"}
    C -->|否| F["回滚并返回错误"]
    C -->|是| D{"发送者 7 的 U3 已存在？"}
    D -->|是| E{"会话、类型、内容一致？"}
    E -->|否| F
    E -->|是| G["复用原消息 ID 和 seq"]
    D -->|否| H["读取 next_seq，插入消息 905"]
    H --> I["更新会话，插入 Outbox 任务 E3"]
    I --> J["事务提交成功"]
    G --> J
    J --> K["返回 message.accepted"]
```

正常提交后，只看和这条文字消息直接相关的三张表。

| 表 | 提交前 | 提交后 |
| --- | --- | --- |
| `conversations` 的 42 | `next_seq=3, last_message_id=902` | `next_seq=4, last_message_id=905`，同时更新最后消息时间 |
| `messages` | 没有 U3 | 新增 `id=905, conversation_id=42, seq=3` |
| `message_outbox` | 没有 E3 | 新增 `event_id=E3, message_id=905, status=0` |

`last_message_id` 方便查会话摘要。建表时这里特意没有反向外键，避免与 `messages.conversation_id` 形成循环依赖。发送事务负责一起更新这两个表。

### 3.2 两台服务器同时发送，谁拿到第 3 号？

用下面这句简化 SQL 理解 [LockConversationForUpdate](../server/internal/repository/conversation.go)。它在事务中给目标会话行加写锁，下文只展示语句，不需要手工运行。

```sql
SELECT id, next_seq FROM conversations WHERE id = 42 FOR UPDATE;
```

| 时刻 | 节点 01 的事务 | 节点 02 的事务 |
| --- | --- | --- |
| T1 | 锁到会话 42，读到 3 | 也想锁会话 42，等待 |
| T2 | 写消息，将下一序号改为 4 | 继续等待 |
| T3 | 提交，释放锁 | 取得锁，读到 4 |
| T4 | 已结束 | 为自己的消息分配 4 |

如果 T2 之后 Outbox 插入失败，节点 01 的整笔事务回滚。节点 02 取得锁时仍能读到 3。另一个会话 88 有自己的会话行，可以独立分配序号。

**在 Go 里怎样看出这些写入共用一个事务？** 打开 [transaction.go](../server/internal/repository/transaction.go)，`WithinTransaction` 把 GORM 的事务句柄放进 `txCtx`。业务方法把这个上下文传给多个仓储，仓储里的 `databaseFor` 再取回同一个事务句柄。读 [MessageService.Send](../server/internal/service/message.go) 时沿着 `txCtx` 往下找，就能圈出事务范围。

### 3.3 确认包丢了，为什么再发不会多一条？

数据库已经提交，小林却在收到下面的确认前掉线了。

```json
{
  "v": 1,
  "type": "message.accepted",
  "request_id": "r-3",
  "data": {
    "client_msg_id": "a311bdb8-d3a5-4693-90e4-d1a8a53bd543",
    "conversation_id": "42",
    "message_id": "905",
    "seq": "3",
    "created_at": "2026-12-25T09:00:00Z"
  }
}
```

在仍有发送权限的前提下，小林用同一个 U3 重试，服务端查到 905，再核对会话、类型和内容。三者一致就返回原来的 `905` 和 `3`。如果把内容改为「周六见」却仍复用 U3，服务端返回幂等冲突 `15001`。

**幂等**在这里的意思是，同一条发送操作执行多次，数据库里的业务结果和执行一次相同。小林想再说一遍完全相同的话时，应生成新的 UUID。

<a id="redis"></a>

## 4. Redis 怎样找到小周？

### 4.1 先认识进程内的 Hub

[Hub](../server/internal/im/hub.go) 的核心是一张受读写锁保护的 Go 映射表。可以把它简化为下面的形式。

```go
// 键是用户 ID，值是当前进程持有的活动连接。
clients map[uint64]*Client
```

节点 02 的 `clients[12]` 指向小周的连接对象，里面有 WebSocket、连接编号、发送队列和关闭信号。节点 01 访问自己的 `clients[12]` 时，通常找不到小周。于是所有节点约定，把「用户在哪个节点」写进 Redis。

| 位置 | 用用户 12 查到什么 | 范围 |
| --- | --- | --- |
| MySQL 的 `user_sessions` | 登录记录 61 是否有效 | 所有节点共享，登录可能仍有效但用户已断网 |
| Redis 的 `im:route:12` | 节点 02、连接 B、登录记录 61 | 所有节点共享，有过期时间 |
| 节点 02 的 Hub | `clients[12]` 指向连接 B 的实际对象 | 只属于该进程 |

### 4.2 Redis 里的键与频道

Redis 的**键**能在有效期内反复查询。**频道**用于发布与订阅（Pub/Sub），订阅者只能接到订阅期间到达的通知。频道名看起来和键很像，但不能用 `GET` 读出上一条频道通知。

| 真实命名示例 | 形式 | 写入或发布的内容 | 有效期或接收方 |
| --- | --- | --- | --- |
| `im:node:node-02` | 字符串键 | 节点 02 本次启动的 `instance_id` | 90 秒，每 30 秒续租 |
| `im:route:12` | 字符串键 | 用户 12 的 JSON 路由 | 90 秒，每 30 秒续租 |
| `im:rate:7:send` | 计数键 | 用户 7 在当前窗口内的发送次数 | 1 秒，限 20 次 |
| `im:rate:7:search` | 计数键 | 用户 7 的搜索次数 | 1 分钟，限 60 次 |
| `im:rate:auth:login:192.0.2.8` | 计数键 | 按服务端识别的来源 IP 统计登录尝试 | 1 分钟，限 30 次 |
| `im:notify:node-02` | Pub/Sub 频道 | 消息定位信息或回执变化 | 节点 02 的通知订阅 |
| `im:kick:node-02` | Pub/Sub 频道 | 要关闭的用户 ID 和旧连接 ID | 节点 02 的踢线订阅 |

注册和刷新也按来源 IP 计数，动作分别为 `register`、`refresh`，每分钟限 10 次、60 次。当前 HTTP 限流键使用 Gin 的 `ClientIP()`，经过代理时该值取决于可信代理设置。

Redis 的键名由 [routes.go](../server/internal/infrastructure/redis/routes.go) 和 [限流中间件](../server/internal/api/middleware/ratelimit.go) 拼接。项目中的数字直接放在冒号后面，例如 `im:route:12`。当前发送链路里的聊天历史从 MySQL 读取。

小周的路由值如下，B 是为了便于阅读使用的连接短名。

```json
{"node_id":"node-02","conn_id":"B","session_id":"61"}
```

分发器读到这份路由后，向 `im:notify:node-02` 发布一条通知。

```json
{"message_id":"905","conversation_id":"42","seq":"3","user_id":"12","conn_id":"B"}
```

通知里没有聊天正文。节点 02 收到后，用 `message_id` 查询消息，复核小周的成员资格和历史可见范围，检查会话与序号，再让 Hub 找到连接 B。匹配成功才进入发送队列。

### 4.3 为什么既有心跳，又有过期时间？

- **WebSocket 心跳**检查连接还能否通信。写协程约每 30 秒发送 Ping，收到 Pong 后延长读取期限。读取期限为 65 秒。
- **Redis 租约**限制一条在线记录能保存多久。进程活着时每 30 秒续一次，若进程突然退出，最后一次续租约 90 秒后记录自动过期。剩余有效秒数常写作 TTL。
- **身份复验**检查这条连接是否仍有权处理请求。服务端定期复查登录和路由归属，处理业务帧前也会检查。

因此，偶尔查到在线路由但连接已经断开是可能的。路由表示一个近期有效的投递位置，最终的送达进度看用户回执。

### 4.4 旧连接晚退出，为什么不会删掉新连接？

把时间拨到连接 B 刚建立的时候。小周原来在节点 01，连接叫 A。网络抖动后，他在节点 02 建立连接 B。节点 01 此时还没检测到 A 已经失效。

```mermaid
sequenceDiagram
    participant Old as 节点 01（旧连接 A）
    participant R as Redis
    participant New as 节点 02（新连接 B）
    Old->>R: 写入用户 12 的路由 A
    New->>R: 原子替换为 B，取回旧路由
    R-->>New: 旧路由在节点 01，连接 A
    New->>R: 向节点 01 的 kick 频道发布关闭 A
    R-->>Old: 关闭用户 12 的连接 A
    Old->>R: 仅当当前连接仍为 A 才删除
    R-->>Old: 当前为 B，保留新路由
```

如果旧节点先读取路由，稍后再单独执行删除，新节点可能恰好在这两步之间写入 B。项目把「取值、比较、删除」写在一个 Redis Lua 脚本里执行，其他命令不会插到中间。这就是这里所说的**原子操作**。

[路由脚本](../server/internal/infrastructure/redis/routes.go) 里有三处值得对照阅读。

| 脚本 | 做什么 | 为什么 |
| --- | --- | --- |
| `setRouteScript` | 读旧值，再写带过期时间的新值，返回旧值 | 知道该通知哪台旧节点 |
| `renewRouteScript` | `conn_id` 匹配才执行 `PEXPIRE` | A 无法替 B 延长有效期 |
| `deleteRouteScript` | `conn_id` 匹配才执行 `DEL` | A 无法删掉 B 的路由 |

同一节点内换连接时，Hub 也会替换旧对象。节点本身的注册则以 `node_id` 为键，用 `SET NX` 在键不存在时取得租约，用 `instance_id` 区分同名节点的不同启动次数。

### 4.5 限流为什么也使用 Redis？

假设用户 7 在一个窗口内发出 21 个发送请求。计数器从 1 增加到 21，前 20 个通过限流检查，第 21 个收到限流错误。多个 Go 节点共享计数键，用户即使中途重连到另一个节点，也沿用当前窗口的计数。

[Allow 方法](../server/internal/infrastructure/redis/redis.go) 的 Lua 脚本先执行 `INCR`，仅在计数变成 1 时设置 `PEXPIRE`。窗口从首次请求开始，后续请求不延长窗口。把两步放在一起，避免计数已经写入、过期时间却没设置的情况。

**读图练习。** 如果教学环境里已经有用户 12 的连接，可以用以下只读命令观察路由。没有 Redis 也可以直接根据上面的例子推演。

```text
GET im:route:12
TTL im:route:12
GET im:node:node-02
PUBSUB NUMSUB im:notify:node-02 im:kick:node-02
```

第一条读取 JSON，第二条看剩余秒数，第三条查节点实例，最后一条查两个频道各有多少订阅者。频道有订阅者只能说明有人在监听，无法据此判断消息 905 是否已读。

<a id="kafka"></a>

## 5. 已经知道小周在哪，为什么还要 Outbox 和 Kafka？

### 5.1 一次数据库提交，留下两份记录

假设程序先把 905 提交到 MySQL，下一行代码准备调用 Kafka，进程却突然退出。消息在历史里，其他进程如何知道它还有一项分发工作没做？

GoIM 把「有一条新消息要发布」也作为一行数据，写进 `message_outbox`。这就是**事务性发件箱**（Transactional Outbox）。它和 905 在同一个 MySQL 事务中提交。任何一个运行中的节点都可以继续处理这项任务。

| `message_outbox` 字段 | 用 E3 理解 |
| --- | --- |
| `event_id`、`message_id` | E3 对应消息 905，同一任务重试继续使用 E3 |
| `event_type`、`payload` | 事件类型为 `message.created`，JSON 中带定位消息所需的信息 |
| `status` | 0 待发布，1 发布中，2 已发布，3 失败保留 |
| `attempts`、`next_retry_at` | 已经领取多少次，下次何时可以再领取 |
| `lease_until`、`claim_token` | 本次领取何时过期，谁有资格回写本次结果 |
| `created_at`、`published_at` | 创建时间与成功标记发布时间 |

### 5.2 两个节点怎样分工领取？

后台任务称为 Worker。每个节点都运行 [Outbox Worker](../server/internal/worker/outbox.go)，通过 [Outbox 仓储](../server/internal/repository/outbox.go) 领取任务。

```mermaid
flowchart LR
    P["0 待发布"] -->|到期领取| W["1 发布中"]
    W -->|Kafka 确认并回写| S["2 已发布"]
    W -->|失败且可重试| P
    W -->|租约到期后重新领取| W
    W -->|格式错误或重试耗尽| F["3 失败保留"]
```

1. **先领取。** 用短事务执行 `FOR UPDATE SKIP LOCKED`，跳过已被其他事务锁住的记录。每次最多领取 32 条，写入新的 `claim_token` 和 30 秒租约，增加 `attempts`，随即提交。
2. **再发布。** 事务结束后逐条发送给 Kafka。每轮处理结束约等 1 秒再扫描。等待 Kafka 确认期间，领取时的 MySQL 行锁已经释放。
3. **按领取标识回写。** 节点 01 领取 E3 后停顿，租约过期，节点 02 接管并换掉 `claim_token`。节点 01 恢复后拿旧标识更新，条件匹配不到，无法覆盖新结果。
4. **失败后重试。** 退避基准依次为 1、2、4、8、16、32、60 秒，之后维持 60 秒，另加最多 25% 随机延迟。发布失败时如果领取次数达到 11 次，任务标记为失败并保留。格式永久错误可以直接进入失败状态。

如果 Kafka 已经接收 E3，节点却在回写前退出，E3 仍可能再发布一次。`claim_token` 保护数据库回写，`event_id` 标记同一事件，`message_id` 标记同一条聊天记录。这三个字段各自处理不同问题。

### 5.3 Kafka 里的消息长什么样？

Kafka 的 **Topic** 是一类事件的名称。一个 Topic 可以分成多个**分区**（Partition），每个分区有自己的记录位置 **offset**。同一个**消费组**中的多个消费者分担这些分区。默认配置见 [config.example.yaml](../server/config.example.yaml)。

| 项目 | 在 GoIM 中的值或含义 |
| --- | --- |
| Topic | `im.message.created` |
| 记录的 Key | 会话 ID 的字符串 `"42"`，生产者按它做哈希分区 |
| 记录的 Value | 下方这份 JSON，描述消息 905 已创建 |
| 消费组 | `im-dispatch-v1`，由各 Go 节点共享 |
| 写入确认 | `RequireAll`，等待同步副本确认。示例部署只有一个 broker |

```json
{
  "version": 1,
  "event_id": "df204234-b178-4a8e-9f2a-697a4f561e19",
  "event_type": "message.created",
  "message_id": "905",
  "conversation_id": "42",
  "seq": "3",
  "created_at": "2026-12-25T09:00:00Z"
}
```

分区内的 offset 记录事件进入 Kafka 的先后。会话的 `seq` 记录消息在 MySQL 中的业务顺序。假如第 3 条第一次发布失败，第 4 条先进入 Kafka，消费顺序就可能是 4、3。重建聊天历史时按 `seq` 排列。

### 5.4 负责消费的节点怎样把消息交给另一个节点？

下图只画发给小周的那一路。实际 [Dispatcher](../server/internal/worker/dispatcher.go) 遍历当前成员，对每个有路由的成员分别发布通知。消费者和持有接收方连接的节点可以相同，也可以不同。

```mermaid
sequenceDiagram
    participant W as 任一节点的 Worker
    participant K as Kafka
    participant D as 负责该分区的 Go 消费者
    participant M as MySQL
    participant R as Redis
    participant B as 节点 02
    W->>K: 发布 E3，Key 为 42
    K-->>W: 确认写入
    W->>M: 将 E3 标为已发布
    K-->>D: 读取 E3
    D->>M: 用 905 查消息和当前成员
    D->>R: 查询用户 12 的路由
    R-->>D: node-02，连接 B
    D->>R: 向节点 02 发布轻量通知
    R-->>B: 消息 905，用户 12，连接 B
    B->>M: 复核消息与成员可见范围
    B->>B: Hub 找到 B，排队发送 message.push
    D->>K: 所有成员分发处理成功后提交 offset
```

图中有两条独立的进度线。Worker 收到 Kafka 确认就可以回写 Outbox。消费者完成分发处理就可以提交 offset，**无需等待目标节点写完 WebSocket**。图中箭头展示一种可能的先后顺序。

[Kafka 消费循环](../server/internal/infrastructure/kafka/kafka.go) 使用 `FetchMessage` 取记录，处理成功后才调用 `CommitMessages`。若查询数据库或发布 Redis 通知遇到暂时错误，会退避后重做这条事件。已经通知过的成员可能再次收到推送。格式永久错误会记录日志并跳过。

| 组件 | 负责哪一段 | 小周离线时会怎样？ |
| --- | --- | --- |
| MySQL `messages` | 长期保存可查询的聊天记录 | 905 仍在会话 42 中 |
| MySQL `message_outbox` | 记录需要发布的任务 | 发布工作继续 |
| Kafka | 在分区中保存事件，分配消费工作 | 消费者照常处理 E3 |
| Redis Pub/Sub | 把实时通知交给持有连接的节点 | 没有路由时跳过，频道不为离线用户存历史 |

**记住两次查找。** Kafka 消费组决定「谁来处理 E3」，Redis 路由决定「谁手里有小周的连接」。两个问题的答案可能是不同的 Go 进程。

<a id="history"></a>

## 6. 小周离线十分钟，回来后怎样找到 905？

### 6.1 先看进度，再补数据

回到开头的场景。小周上一次连续收到会话 42 的第 2 条消息。离线期间小林发送了第 3 条，MySQL 已经提交。实时通知没有送到，之后也没有人再说话。

1. 小周再次登录或重连后，查询 `GET /api/v1/conversations`。会话 42 的 `last_seq` 是 `"3"`，由 `next_seq - 1` 得到。
2. 已经连续收到的位置是 2，而服务端有 3 条，说明还差一条。请求 `GET /api/v1/conversations/42/messages?after_seq=2&limit=50`。
3. 服务端先检查小周仍是成员，然后返回第 3 条。确认连续收到后，小周可以报告送达位置 3，读完后再报告已读位置 3。

下面是这次历史响应的 `data` 部分。对照第 3 章，发送确认中的 `message_id` 在历史消息对象中写作 `id`，请求里的 `"text"` 在这里编码为数字 1。

```json
{
  "items": [
    {
      "id": "905",
      "conversation_id": "42",
      "sender_id": "7",
      "client_msg_id": "a311bdb8-d3a5-4693-90e4-d1a8a53bd543",
      "seq": "3",
      "msg_type": 1,
      "content": {"text": "周五三点见。"},
      "created_at": "2026-12-25T09:00:00Z"
    }
  ],
  "has_more": false,
  "next_seq": "3"
}
```

**为什么这里的 `next_seq` 是 3，会话表里却是 4？** 历史响应的同名字段表示下一页请求应带的边界，这次补拉到 3，下次从 `after_seq=3` 继续。会话表里的字段表示下一条新消息可以分配的序号，所以是 4。

**如果最后一条通知恰好丢了，后面也没有新消息，怎么知道该补？** 周期查询会话摘要，比较 `last_seq` 和连续收到的位置。这样即便一直没有新的推送触发跳号检测，也有机会发现差异。

### 6.2 两种翻页方向

**游标**是上次处理到的位置。在这里，位置用会话内的 `seq` 表示。假设同一会话后来已有 8 条消息，当前用户从第 1 条起都有权读取。

| 目的 | 请求参数 | 本页返回的 `seq` | 下一次请求 |
| --- | --- | --- | --- |
| 已经收到 2，继续向后补 | `after_seq=2&limit=3` | 3、4、5 | `after_seq=5` |
| 已经看到 6，向前翻旧记录 | `before_seq=6&limit=3` | 3、4、5 | `before_seq=3` |
| 首次看最近的记录 | `limit=3` | 6、7、8 | `before_seq=6` |

`after_seq` 与 `before_seq` 互斥。向前翻旧记录时，仓储先按降序查出最接近边界的记录，业务层再反转顺序，保证页内从早到晚。默认一页 50 条，最多 100 条。要返回 3 条就尝试读 4 条，多出来的一条用来判断 `has_more`。

下面用一条教学 SQL 把成员权限和补拉条件放在一起。实际代码在 [History](../server/internal/service/message.go) 和 [ListMessages](../server/internal/repository/message.go) 中分步完成。用第 2 章的五条消息和两条单聊成员记录推演，结果只有 `(905, 3, 7)`。

```sql
SELECT m.id, m.seq, m.sender_id
FROM messages AS m
JOIN conversation_members AS cm
  ON cm.conversation_id = m.conversation_id
WHERE cm.user_id = 12
  AND cm.left_seq IS NULL
  AND m.conversation_id = 42
  AND m.seq > cm.joined_seq
  AND m.seq > 2
ORDER BY m.seq ASC
LIMIT 51;
```

### 6.3 送达、已读、未读数各怎么算？

小周读到第 3 条，可以发送以下回执。`through_seq` 表示「一直到这里」，是一条累计确认（ACK）。

```json
{
  "v": 1,
  "type": "message.read",
  "request_id": "read-3",
  "data": {"conversation_id": "42", "through_seq": "3"}
}
```

同一字段也用于 `message.delivered`。服务端把进度记在 `conversation_members` 的小周那一行，遵循下面的关系。

```text
加入时的位置 ≤ 已读位置 ≤ 送达位置 ≤ 当前最后一条消息的序号
joined_seq ≤ last_read_seq ≤ last_delivered_seq ≤ next_seq - 1
```

前半段由数据库约束保护，最后的上限由 [MessageService.Ack](../server/internal/service/message.go) 检查。晚到的旧回执不会降低进度。已读回执到得更早时，也能一并推进送达位置。服务端通过 `receipt.changed` 通知在线成员进度变化。

| 信号 | 谁发出 | 能确认什么 |
| --- | --- | --- |
| `message.accepted` | 处理发送的 Go 节点 | 已经有提交成功的消息记录 |
| Kafka 写入确认 | Kafka broker | 后台事件已写入 Kafka |
| 提交 offset | Kafka 消费者 | 消费组处理位置已经推进 |
| `message.delivered` | 接收方 | 报告已经连续收到指定位置 |
| `message.read` | 阅读方 | 报告已经读到指定位置 |

**为什么不能用最后序号减去已读序号直接算未读？** 假设小周读到了 1，第 2 条由小周本人发送，第 3 条由小林发送。差值是 2，真正需要小周阅读的只有第 3 条。

下面的查询复现 [会话摘要仓储](../server/internal/repository/conversation.go) 的计数条件。`GREATEST` 取两个值中较大的一个。

```sql
SELECT COUNT(*) AS unread_count
FROM messages AS m
JOIN conversation_members AS cm
  ON cm.conversation_id = m.conversation_id
WHERE cm.user_id = 12
  AND cm.left_seq IS NULL
  AND m.conversation_id = 42
  AND m.seq > GREATEST(cm.joined_seq, cm.last_read_seq)
  AND m.sender_id <> cm.user_id;
```

再想一步。若只收到 1、2、4，连续位置仍是 2。应从 `after_seq=2` 补回 3，再将重复的 4 按消息 ID 合并。直接报告已送达 4 会把尚未收到的 3 也算进去。

<a id="files"></a>

## 7. 小林接着发了一份 PDF，文件放在哪里？

假设下一条消息是 `会议安排.pdf`。文件本身可能有几 MiB，聊天列表只需要知道文件名、大小和类型。GoIM 把文件字节存入自建 MinIO，用 MySQL 记录归属和访问条件。

**Bucket** 是存放对象的容器。**Object Key** 是对象在 Bucket 内的名字。两个人上传同名 PDF 时，服务端分别生成随机对象键，两份文件可以独立保存。

```mermaid
flowchart TD
    A["HTTP 上传 PDF"] --> B["Go 校验内容、大小并计算 SHA-256"]
    B --> C["MySQL 创建附件 71，状态 0"]
    C --> D["MinIO 按随机对象键保存文件"]
    D --> E["MySQL 标记就绪，状态 1"]
    E --> F["message.send 引用附件 71"]
    F --> G["同一事务写入消息、绑定附件、写 Outbox"]
    G --> H["附件状态 2，记录 message_id"]
    H --> I["下载时检查当前成员和消息可见范围"]
    I --> J["Go 从 MinIO 读取并流式返回文件"]
```

### 7.1 上传文件和发送文件消息是两个步骤

1. `POST /api/v1/files/upload` 使用 `multipart/form-data` 上传文件。服务端检查文件名、大小和内容类型，计算 SHA-256。图片上限 10 MiB，普通文件上限 20 MiB。上传完成后返回附件 ID，假设为 71。
2. 小林用 `message.send` 引用 71。下面只展示请求的 `data` 部分。

```json
{
  "client_msg_id": "40c7ef4f-cb8d-48c2-8c56-f52dfe4b7b9b",
  "conversation_id": "42",
  "msg_type": "file",
  "content": {"attachment_id": "71"}
}
```

发送事务核对这份附件由用户 7 上传、状态就绪且还没绑定，然后把新消息的 ID 写入 `attachments.message_id`。文件上传过程中不需要持有会话的序号分配锁。

### 7.2 为什么知道附件 ID 还要检查权限？

| `attachments.status` | 含义 | 谁可以通过下载接口读取 |
| ---: | --- | --- |
| 0 | 待上传或上传中 | 尚未开放下载 |
| 1 | 已就绪，尚未绑定消息 | 上传者本人 |
| 2 | 已绑定消息 | 该消息所属会话的当前成员，且消息在其可见范围内 |
| 3 | 表结构定义的已删除状态 | 下载接口不提供 |

小周访问 `GET /api/v1/files/71/download` 时，服务端按 `附件 71 → 绑定的消息 → 会话 42 → 小周的成员记录` 逐步判断。通过后，由 Go 代理返回文件流。上传成功后如果数据库标记就绪失败，[文件服务](../server/internal/service/file.go) 会尝试清理本次上传的对象和待上传记录。这类跨系统失败后的清理称为**补偿**。

头像也存放在 MinIO。用户头像由 `users.avatar_key` 定位，群头像由 `conversations.avatar_key` 定位，它们各有读取接口。头像更新不需要创建聊天消息。

<a id="practice"></a>

## 8. 打开项目，沿着调用关系读 Go 代码

### 8.1 第一次读启动过程

从 [main.go](../server/main.go) 进入 [cmd/server.go](../server/cmd/server.go)，再打开 [internal/app/app.go](../server/internal/app/app.go)。先把 `New` 和 `Run` 两个函数分开看。

| 位置 | 找什么 | 可以理解的概念 |
| --- | --- | --- |
| `cmd.runServer` | Cobra 解析 `server` 命令，Viper 读取工作目录中的 `config.yaml`，初始化 Zap | 参数、配置和日志怎样进入程序 |
| `app.New` | 打开 MySQL、Redis，构造仓储、服务、Hub、HTTP 处理器和后台任务 | 构造时把需要的对象传进来，称为依赖注入 |
| `app.Run` | 先注册 Redis 节点和订阅，再启动后台任务与 HTTP 服务 | 服务什么时候可以接受请求 |
| `App.Ready` | 运行标志、MySQL 和 Redis 连通性 | `/healthz` 用于检查进程存活，`/readyz` 用于检查当前就绪条件 |
| `App.Close` 与 `Run` 的退出逻辑 | 取消上下文，关闭连接，等待后台任务退出，释放资源 | Go 的 `context` 如何传递停止信号 |

从仓库进入 `server/` 后，`go run . server` 会读取 `server/config.yaml`。初学时看 [配置模板](../server/config.example.yaml) 就够了。多个节点共享数据库、Redis、Kafka 主题与消费组，以及用于验证 JWT 的密钥。每个节点使用不同的 `node_id`，同机直接启动多个进程时还要使用不同端口。

### 8.2 第二次只追一个 HTTP 请求

以 `GET /api/v1/conversations/42/messages?after_seq=2` 为例。按表中顺序点击文件，用编辑器搜索函数名。

| 顺序 | 文件与函数 | 带着哪个问题读 |
| ---: | --- | --- |
| 1 | [router.go](../server/internal/api/router/router.go) 的 `registerAuthenticatedRoutes` | 哪个路径映射到历史查询？ |
| 2 | [middleware/auth.go](../server/internal/api/middleware/auth.go) 的 `Auth` | 小周的用户 ID 从哪里来？ |
| 3 | [handler/message.go](../server/internal/api/handler/message.go) 的 `History` | 路径中的 42 和查询参数 2 在哪转换成整数？ |
| 4 | [service/message.go](../server/internal/service/message.go) 的 `History` | 哪里检查成员身份，哪里决定翻页方向？ |
| 5 | [repository/message.go](../server/internal/repository/message.go) 的 `ListMessages` | 哪个条件排除了加入前的历史？ |
| 6 | [mapper/user.go](../server/internal/api/mapper/user.go) 的 `ToMessageResponse` | 数据库模型怎样转换成对外的消息字段？ |
| 7 | [response.go](../server/internal/api/response/response.go) 的 `Success` 和 `Fail` | 响应如何统一成 `code`、`message`、`data` 和 `request_id`？ |

DTO 是对外传输的数据结构，Model 对应内部数据模型，Mapper 负责转换。例如数据库用户表包含密码哈希，对外用户资料只选取需要展示的字段。遇到业务错误时，[AppError](../server/pkg/errcode/error.go) 保留业务码和底层错误链。HTTP 层用业务码映射状态，如非成员查询历史返回 `14002 / HTTP 403`。

### 8.3 第三次追一条实时消息

先沿下列两段分别阅读。两段可以由不同进程在不同时间执行，连接点就是 `message_outbox` 中的一行。

- **同步写入**　[handleMessageSend](../server/internal/api/handler/websocket.go) → [MessageService.Send](../server/internal/service/message.go) → [Create 与 CreateOutbox](../server/internal/repository/message.go) → `message.accepted`。
- **异步分发**　[OutboxWorker.scan](../server/internal/worker/outbox.go) → [Publish 与 Consume](../server/internal/infrastructure/kafka/kafka.go) → [Dispatcher.Handle](../server/internal/worker/dispatcher.go) → [consumeNotifications](../server/internal/im/router.go) → [EncodeNotification](../server/internal/api/handler/websocket.go) → [SendToConnection 与 WritePump](../server/internal/im/hub.go)。

`WritePump` 是负责向单条 WebSocket 连接写普通数据的协程。发送队列容量为 256。队列满时会关闭慢连接，避免其他用户一直等待。重新连接后仍可根据会话进度查询 MySQL 历史。

### 8.4 做四个不依赖真实中间件的实验

准备好 Go 和项目依赖后，从仓库根目录打开 PowerShell。以下命令分别选中一个现有测试，使用内存替身或测试用 Redis 兼容服务，无需填写真实业务配置。`-count=1` 表示本次重新执行，`-v` 会输出测试名和结果。

```powershell
Set-Location server
go test -count=1 -v ./internal/service -run '^TestSendMessageCommitsSequenceIdempotencyAndOutbox$'
go test -count=1 -v ./internal/infrastructure/redis -run '^TestRouteLuaOwnershipRenewalAndTTL$'
go test -count=1 -v ./internal/worker -run '^TestOutboxWorkerBackoffAndPermanentFailure$'
go test -count=1 -v ./internal/service -run '^TestMessageAckCursorsAreMonotonicAndBounded$'
```

| 实验 | 打开测试文件，观察它检查了什么 |
| --- | --- |
| 重复发送 | [message_test.go](../server/internal/service/message_test.go) 中第二次发送复用原 ID 和序号，修改正文后产生冲突 |
| 连接替换 | [routes_test.go](../server/internal/infrastructure/redis/routes_test.go) 中旧连接尝试续租或删除新路由时的返回值 |
| 发布失败 | [outbox_test.go](../server/internal/worker/outbox_test.go) 中如何区分延迟重试与最终失败 |
| 累计回执 | [message_test.go](../server/internal/service/message_test.go) 中旧回执和超过会话上限的回执分别怎样处理 |

### 8.5 合上代码，试着回答

1. 两个节点各收到用户 7 的一次 U3，哪两个字段能防止重复写入？
2. 小周的 JWT 仍有效，为什么 Redis 里可能没有 `im:route:12`？
3. E3 已经被 Kafka 接收，小周却没收到推送。小周如何找回第 3 条消息？
4. 群 88 的 `next_seq=8`，小夏此时加入。她能通过历史接口读到第 7 条吗？
5. 节点 01 消费 E3，节点 02 持有连接 B。由谁执行 WebSocket 写入？

<details>
<summary>展开核对答案</summary>

1. `sender_id` 与 `client_msg_id` 的联合唯一索引。服务层还会核对会话、消息类型和内容。
2. 登录授权仍在有效期内，WebSocket 可以已经断开，路由也可能已经清理或过期。
3. 比较会话摘要里的最新序号和连续收到的位置，从 `after_seq=2` 查询 MySQL 历史。
4. 不能。加入时 `joined_seq=7`，可读取的第一条是 8。
5. 节点 02。节点 01 查询路由并发布通知，节点 02 用 Hub 定位连接 B，再由该连接的写协程发出。

</details>

回到开头。小林那句话一直保存在 MySQL 的 `messages` 表中，编号 905，在会话 42 中排第 3。小周重新上线时，接待他的节点会登记新路由。即使十分钟前的通知早已消失，任一通过鉴权的服务节点仍能按会话与序号查回这句话。

**继续阅读**　[完整建表脚本](../server/sql/init.sql) · [HTTP 与 WebSocket 契约](API.md) · [服务端架构与数据库设计](SERVER_DESIGN.md) · [部署说明](../deploy/README.md)
