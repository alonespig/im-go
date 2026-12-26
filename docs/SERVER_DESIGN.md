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

[建表脚本](../server/sql/init.sql)定义了 10 张 InnoDB 表。下表可直接跳到各表的字段和索引，也可以先看[会话列表里的未读数怎么算](#211-会话列表里的未读数怎么算)。

| 业务 | 数据表 | 设计问题 |
| --- | --- | --- |
| 账号与登录 | [用户账号](#21-用户账号-users) · [登录记录](#22-登录记录-user_sessions) | 两个请求同时刷新令牌，为什么只有一个能成功？ |
| 好友 | [好友申请](#23-好友申请-friend_requests) · [好友关系](#24-好友关系-friendships) | 如何拦住双向重复申请，又保留申请历史？ |
| 聊天关系 | [会话](#25-会话-conversations) · [单聊映射](#26-单聊映射-direct_pairs) · [会话成员](#27-会话成员-conversation_members) | 怎样保证两人只有一个单聊？新群成员从哪条消息开始读？ |
| 消息与文件 | [消息](#28-消息-messages) · [消息发布任务](#29-消息发布任务-message_outbox) · [附件](#210-附件-attachments) | 重试会不会重复入库？Kafka 暂时不可用怎么办？ |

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

各表使用 `utf8mb4` 和 `utf8mb4_0900_ai_ci`。时间按 UTC 存到毫秒，所有 `updated_at` 都带有 `ON UPDATE CURRENT_TIMESTAMP(3)`。字段表中“—”表示建表时未声明默认值，`NULL` 表示允许留空且默认空值。外键在对应字段后标出。

联合索引的列顺序与建表脚本一致。用 MySQL 8.0.43 在空库执行脚本后，共有 79 个字段和 31 个索引。脚本显式定义了 28 个索引（含主键），另 3 个由 InnoDB 为外键自动补建。例如联合主键 `(user_low_id, user_high_id)` 能用于检查第一列的外键，单独检查第二列时需要一个以 `user_high_id` 开头的索引。

### 2.1 用户账号 users

账号名用来登录，昵称用来展示。两个人都可以叫“小林”，却不能用同一个账号名注册。其他表一律通过 `id` 关联用户，改昵称、换头像只需更新这一行。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `id` | `BIGINT UNSIGNED` | 否 | `AUTO_INCREMENT` | 用户 ID |
| `username` | `VARCHAR(32)` | 否 | — | 登录名，写入前去掉首尾空格并转为小写 |
| `password_hash` | `VARCHAR(255)` | 否 | — | bcrypt 生成的密码哈希 |
| `nickname` | `VARCHAR(64)` | 否 | — | 显示昵称，可重名。注册时留空则由服务端填入登录名 |
| `avatar_key` | `VARCHAR(255)` | 是 | `NULL` | 头像在 MinIO 中的对象键。旧账号允许为空，新注册必须上传头像 |
| `status` | `TINYINT` | 否 | `1` | 账号状态，0 禁用，1 正常 |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 注册时间 |
| `updated_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 账号资料或状态最后修改时间 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `id` | 按用户 ID 查资料，供其他表引用 |
| `uk_users_username` | 唯一 | `username` | 按登录名查账号，阻止并发注册重名账号 |

表级检查（`CHECK`）要求 `status IN (0, 1)`。

[登录](../server/internal/service/auth.go)时按完整用户名查询。即使两个注册请求同时查到名字可用，唯一索引也只允许其中一个写入。搜索用户时可以只输入名字中间的几个字母，像 `username LIKE '%lin%'` 这样的查询就没法利用索引前缀缩小查找范围。

### 2.2 登录记录 user_sessions

同一用户今天在电脑上登录、明天再登录，会有两条记录。退出登录只撤销相应的那一条。禁用整个账号则改 `users.status`，鉴权时两张表都要检查。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `id` | `BIGINT UNSIGNED` | 否 | `AUTO_INCREMENT` | 登录记录 ID，写入访问令牌的会话声明 |
| `user_id` | `BIGINT UNSIGNED` | 否 | — | 这次登录所属的用户，外键 → `users.id` |
| `device_id` | `VARCHAR(64)` | 否 | — | 登录设备标识，可重复 |
| `refresh_hash` | `CHAR(64)` | 否 | — | 刷新令牌的 SHA-256 摘要，64 位十六进制字符串 |
| `expires_at` | `DATETIME(3)` | 否 | — | 这次登录的过期时间，刷新时更新 |
| `revoked_at` | `DATETIME(3)` | 是 | `NULL` | 撤销时间，空值表示尚未撤销 |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 登录时间 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `id` | 按访问令牌中的登录记录 ID 验证或撤销登录 |
| `uk_user_sessions_refresh_hash` | 唯一 | `refresh_hash` | 按刷新令牌摘要找到唯一一条登录记录 |
| `idx_user_sessions_user_revoked` | 普通 | `user_id, revoked_at` | 可按用户筛选未撤销的记录，是否过期还要看 `expires_at` |

两次请求同时拿着旧令牌刷新，可能都查到同一行。[更新摘要](../server/internal/repository/session.go)时再加上 `id = ? AND refresh_hash = ? AND revoked_at IS NULL`，先成功的请求会改掉摘要，后一个就匹配不到了。这里允许同一用户有多条登录记录，当前生效的 WebSocket 连接由 Redis 路由决定。

### 2.3 好友申请 friend_requests

用户 8 向用户 3 发申请，需要保留发起方向，才能判断谁有权取消、谁有权同意或拒绝。去重时则要把 8 → 3 和 3 → 8 当作同一对人。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `id` | `BIGINT UNSIGNED` | 否 | `AUTO_INCREMENT` | 本次申请的 ID |
| `requester_id` | `BIGINT UNSIGNED` | 否 | — | 申请人，可以取消申请，外键 → `users.id` |
| `target_id` | `BIGINT UNSIGNED` | 否 | — | 接收人，可以同意或拒绝申请，外键 → `users.id` |
| `remark` | `VARCHAR(255)` | 否 | `''` | 申请附言 |
| `status` | `TINYINT` | 否 | `0` | 0 待处理，1 已同意，2 已拒绝，3 已取消 |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 发出申请的时间 |
| `updated_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 申请状态最后变更时间 |
| `pending_pair` | `VARCHAR(64)` | 是 | `STORED` | 待处理时为 `小ID:大ID`，处理完变成 `NULL` |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `id` | 按申请 ID 加锁并处理指定申请 |
| `uk_friend_requests_pending_pair` | 唯一 | `pending_pair` | 同一对用户最多只有一条待处理申请 |
| `idx_friend_requests_target_status_created` | 普通 | `target_id, status, created_at` | 按接收人查收到的申请，可按状态和时间筛选 |
| `idx_friend_requests_requester_status_created` | 普通 | `requester_id, status, created_at` | 按申请人查发出的申请，可按状态和时间筛选 |

表级检查（`CHECK`）要求 `requester_id <> target_id`、`status IN (0, 1, 2, 3)`。

`pending_pair` 是存储生成列。状态为 0 时，MySQL 用 `LEAST` 和 `GREATEST` 把两个 ID 排好序，再用冒号拼起来。即使两个人同时点了“添加好友”，生成的都是 `3:8`，唯一索引会拦住第二次写入。申请被拒绝后，这一列自动变成 `NULL`。MySQL 的唯一索引允许多个 `NULL`，所以能保留历次申请，也能重新申请。

[申请列表](../server/internal/repository/friend.go)按 `created_at DESC, id DESC` 排序。查“我收到的待处理申请”时，前两列 `target_id` 和 `status` 都已确定，接着就能按时间查。若要混合展示所有状态，索引中间隔了一列 `status`，结果可能还需要排序。

### 2.4 好友关系 friendships

用户 3 同意申请时，服务端在同一事务里把申请状态改为已同意，并写入好友关系 `(3, 8)`。以后判断两个人能不能私聊，直接查当前关系即可，无须翻查历次申请。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `user_low_id` | `BIGINT UNSIGNED` | 否 | — | 两人中较小的用户 ID，外键 → `users.id` |
| `user_high_id` | `BIGINT UNSIGNED` | 否 | — | 两人中较大的用户 ID，外键 → `users.id` |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 本次成为好友的时间 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `user_low_id, user_high_id` | 给两个 ID 排序后，精确查询或删除好友关系 |
| `idx_friendships_high_low` | 普通 | `user_high_id, user_low_id` | 查找当前用户是较大一方的所有好友 |

表级检查（`CHECK`）要求 `user_low_id < user_high_id`。

一段双向关系只存一行，删除好友时也只删一行。代价是查列表要看两个方向。比如用户 8 的好友有 3 和 12，数据库里存的是 `(3, 8)` 和 `(8, 12)`。主键按第一列找得到后一条，反向索引按第二列找得到前一条。

### 2.5 会话 conversations

一次单聊或一个群各占一行。群名、群头像由全群共用。单聊 17 的两端看到的名称不同，用户 3 看到用户 8 的昵称，用户 8 看到用户 3 的昵称，所以单聊展示信息按对方资料读取。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `id` | `BIGINT UNSIGNED` | 否 | `AUTO_INCREMENT` | 会话 ID |
| `type` | `TINYINT` | 否 | — | 1 单聊，2 群聊 |
| `name` | `VARCHAR(64)` | 是 | `NULL` | 群名称，单聊留空 |
| `avatar_key` | `VARCHAR(255)` | 是 | `NULL` | 群头像的 MinIO 对象键 |
| `owner_id` | `BIGINT UNSIGNED` | 是 | `NULL` | 群主，单聊留空，外键 → `users.id` |
| `next_seq` | `BIGINT` | 否 | `1` | 下一条消息可用的序号，当前最新序号为该值减 1 |
| `last_message_id` | `BIGINT UNSIGNED` | 是 | `NULL` | 最新消息的 ID，空会话没有此值 |
| `last_message_at` | `DATETIME(3)` | 是 | `NULL` | 最新消息的时间，用于会话列表排序 |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 建群或建立单聊的时间 |
| `updated_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 会话最后更新时间，空会话用它排序 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `id` | 按 ID 查会话，发消息和变更成员时锁定这一行 |
| `idx_conversations_owner` | 普通 | `owner_id` | 支持按群主查群，也用于群主外键检查 |

表级检查（`CHECK`）要求 `type IN (1, 2)`、`next_seq >= 1`。

每次发送都要更新这行的 `next_seq`、`last_message_id` 和 `last_message_at`。多维护两个摘要字段，换来列表页能直接收集最后一条消息的 ID，批量查出预览，省去逐个会话寻找最新消息的查询。

`messages.conversation_id` 已经引用会话表。为避免循环引用，`last_message_id` 没有再反向建外键。它是否指向本会话的最后一条消息，由[发送事务](#31-并发写入与消息顺序)负责。

### 2.6 单聊映射 direct_pairs

用户 3 第一次找用户 8 私聊时，服务端创建会话 17，插入 `(3, 8, 17)` 和两条成员记录，三步在同一事务中完成。下次换用户 8 发起，仍然打开会话 17。群聊不写这张表。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `user_low_id` | `BIGINT UNSIGNED` | 否 | — | 单聊双方中较小的用户 ID，外键 → `users.id` |
| `user_high_id` | `BIGINT UNSIGNED` | 否 | — | 单聊双方中较大的用户 ID，外键 → `users.id` |
| `conversation_id` | `BIGINT UNSIGNED` | 否 | — | 这两个人共用的单聊会话 ID，外键 → `conversations.id` |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `user_low_id, user_high_id` | 限制每对用户最多建立一个单聊 |
| `uk_direct_pairs_conversation` | 唯一 | `conversation_id` | 限制一个会话只能对应一对用户，查列表时可反查双方 |
| `fk_direct_pairs_high` | 普通（自动补建） | `user_high_id` | 为较大一方的用户外键提供以该列开头的索引 |

表级检查（`CHECK`）要求 `user_low_id < user_high_id`。

双方同时发起单聊时，两个事务可能都查不到现成的会话。联合主键只允许一方插入，另一方遇到唯一键冲突后回滚，再查询已经建好的会话。

把单聊映射和好友关系分开，才能保留删好友之前的记录。解除好友关系只删 `friendships` 中的 `(3, 8)`，会话 17 和历史仍在。发新消息时必须重新检查好友关系，两人重新加为好友后也能接着聊。

### 2.7 会话成员 conversation_members

同一条群消息，有人已经读了，有人只收到了，还有人当时没入群。服务端在每个成员名下记几个序号，就能判断他能看哪一段、已读到哪里。角色也跟着会话走，用户 3 在项目组是群主，在别的群可以是普通成员。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `conversation_id` | `BIGINT UNSIGNED` | 否 | — | 成员所在的会话，外键 → `conversations.id` |
| `user_id` | `BIGINT UNSIGNED` | 否 | — | 成员用户 ID，外键 → `users.id` |
| `role` | `TINYINT` | 否 | `0` | 0 普通成员，1 管理员，2 群主 |
| `joined_seq` | `BIGINT` | 否 | `0` | 加入时会话已有的最大序号，历史从下一条开始可见 |
| `left_seq` | `BIGINT` | 是 | `NULL` | 离开时的序号，`NULL` 表示仍在会话中 |
| `last_delivered_seq` | `BIGINT` | 否 | `0` | 已报告连续送达的最大序号 |
| `last_read_seq` | `BIGINT` | 否 | `0` | 已报告读过的最大序号 |
| `mute` | `TINYINT` | 否 | `0` | 免打扰标记，0 关闭，1 开启 |
| `joined_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 本次加入时间 |
| `updated_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 角色、成员状态或回执最近变更的时间 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `conversation_id, user_id` | 按会话列成员，或精确定位一个人的成员记录 |
| `idx_conversation_members_user_left_conv` | 普通 | `user_id, left_seq, conversation_id` | 按用户和 `left_seq IS NULL` 找出仍在参与的会话 |

表级检查（`CHECK`）要求 `role IN (0, 1, 2)`、`mute IN (0, 1)`、`joined_seq <= last_read_seq AND last_read_seq <= last_delivered_seq`。

百人群发一条消息，保存一份正文就够了。用户 8 连读十条消息，也只需把自己的 `last_read_seq` 往前移一次。这种做法节省了逐条记录每个人阅读状态的空间，但无法还原每条消息的具体阅读时间。

[邀请成员](../server/internal/service/group.go)时，先查邀请人在本群的角色，再查他与新成员的好友关系。比如管理员想拉人进群，被邀请人得是这位管理员的好友。只加过群主的好友，还得由群主来邀请。

成员退出时，服务端写入 `left_seq`，此后不再允许查询该群历史。重新入群时复用同一行，按当时的最新序号重设加入边界和回执。数据库限制三个序号的相对大小，服务端还要检查上报进度不能超过 `conversations.next_seq - 1`。

### 2.8 消息 messages

消息 9001 是项目组的第 101 条。发送者断线后重试，服务端要认出这是同一次发送。另一位成员补拉历史时，关心的却是第 100 条之后还有哪些消息。这两种查法分别对应下面两个唯一索引。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `id` | `BIGINT UNSIGNED` | 否 | `AUTO_INCREMENT` | 全局消息 ID，供附件、会话摘要和事件引用 |
| `conversation_id` | `BIGINT UNSIGNED` | 否 | — | 所属会话，外键 → `conversations.id` |
| `sender_id` | `BIGINT UNSIGNED` | 否 | — | 发送者，从已认证的连接中取得，外键 → `users.id` |
| `client_msg_id` | `CHAR(36)` | 否 | — | 发送端生成的 UUID，同一次发送重试时沿用 |
| `seq` | `BIGINT` | 否 | — | 会话内的消息序号，从 1 开始 |
| `msg_type` | `TINYINT` | 否 | — | 1 文字，2 图片，3 文件，4 系统消息（预留） |
| `content` | `JSON` | 否 | — | 文字存 `text`，图片和文件存 `attachment_id` |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 消息创建时间，供展示和按时间查询 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `id` | 按消息 ID 读取正文或批量获取会话预览 |
| `uk_messages_sender_client_msg` | 唯一 | `sender_id, client_msg_id` | 同一发送者的同一请求只能写入一次 |
| `uk_messages_conversation_seq` | 唯一 | `conversation_id, seq` | 限制会话内序号唯一，支持按序号范围翻页 |
| `idx_messages_conversation_created` | 普通 | `conversation_id, created_at` | 支持按会话和时间范围查消息 |

表级检查（`CHECK`）要求 `seq >= 1`、`msg_type IN (1, 2, 3, 4)`。

文字和文件的内容不同，所以把各自特有的字段放在 `content` 里。查历史、去重、计算未读都需要的会话、发送者和序号则单独建列，查询时可以直接用索引，无须解析正文。

`(sender_id, client_msg_id)` 没有加 `conversation_id`。如果用户 3 把同一个 UUID 用在两个会话里，后一次会被判定为冲突。换成用户 8 使用相同 UUID，就属于另一位发送者的请求。

补拉用 `WHERE conversation_id = 42 AND seq > 100 ORDER BY seq LIMIT 20`。会话确定后，索引里的序号是有序的。不同会话会交替占用全局 ID，同一毫秒内也可能写入多条消息，所以用 `seq` 排序和检查缺口。序号是否连续取决于分配它的事务，唯一索引本身只能防止重复。

### 2.9 消息发布任务 message_outbox

写入消息 9001 时，服务端同时记下一项待办，提醒后台进程把这条消息的创建事件发给 Kafka。即使事务提交后进程立即退出，其他节点仍能找到这条任务。无论群里有多少人，每条消息只写一条发布任务。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `event_id` | `CHAR(36)` | 否 | — | 事件 UUID，同一事件重试时保持不变 |
| `message_id` | `BIGINT UNSIGNED` | 否 | — | 触发本次发布的消息，外键 → `messages.id` |
| `conversation_id` | `BIGINT UNSIGNED` | 否 | — | 消息所属会话，外键 → `conversations.id` |
| `event_type` | `VARCHAR(48)` | 否 | — | 事件类型，当前为 `message.created` |
| `payload` | `JSON` | 否 | — | 待发布的事件 JSON，含版本、事件标识、消息 ID、会话 ID、序号和创建时间 |
| `status` | `TINYINT` | 否 | `0` | 0 待发布，1 发布中，2 已发布，3 失败 |
| `attempts` | `INT` | 否 | `0` | 已领取次数，超时后被其他节点接管也计一次 |
| `next_retry_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 待发布任务最早可被领取的时间 |
| `lease_until` | `DATETIME(3)` | 是 | `NULL` | 当前领取的租约到期时间，到期后可被接管 |
| `claim_token` | `CHAR(36)` | 是 | `NULL` | 每次领取新生成的 UUID，回写时校验 |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 创建发布任务的时间 |
| `published_at` | `DATETIME(3)` | 是 | `NULL` | 收到 Kafka 确认后记录的发布时间 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `event_id` | 按事件定位任务，回写时另核对领取标识 |
| `uk_message_outbox_message` | 唯一 | `message_id` | 限制一条消息最多对应一条发布任务 |
| `idx_message_outbox_status_next_retry` | 普通 | `status, next_retry_at` | 找 `status = 0` 且 `next_retry_at` 已到的任务 |
| `idx_message_outbox_status_lease` | 普通 | `status, lease_until` | 找 `status = 1` 且 `lease_until` 已过的任务 |
| `fk_message_outbox_conversation` | 普通（自动补建） | `conversation_id` | 为所属会话的外键检查提供索引 |

表级检查（`CHECK`）要求 `status IN (0, 1, 2, 3)`、`attempts >= 0`。

查聊天记录从会话和序号入手，后台发布却要跨会话找所有到期任务。把任务单独存表，重试只改这一行的状态、租约和次数，消息表也不用维护两组调度索引。代价是每条消息多写一行，发布成功后仍会占用空间。

唯一索引管的是“最多一条”。每条新消息都能留下任务，靠的是[消息和任务一起提交](#41-mysql-和-kafka-之间的双写问题)。`published_at` 只说明发布端收到了 Kafka 的确认，收件人是否收到要看成员表的送达进度。

### 2.10 附件 attachments

用户 8 先把议程上传为附件 71，稍后才发送消息 9005。上传完成的那一刻还没有消息 ID，所以 `message_id` 允许为空。文件内容保存在自建 MinIO，数据库只记文件信息和归属。

| 字段 | MySQL 类型 | 可空 | 默认值或生成方式 | 含义 |
| --- | --- | --- | --- | --- |
| `id` | `BIGINT UNSIGNED` | 否 | `AUTO_INCREMENT` | 附件 ID，发送图片或文件时引用 |
| `uploader_id` | `BIGINT UNSIGNED` | 否 | — | 上传者，绑定前校验归属，外键 → `users.id` |
| `message_id` | `BIGINT UNSIGNED` | 是 | `NULL` | 绑定的消息，未绑定时为空，外键 → `messages.id` |
| `object_key` | `VARCHAR(255)` | 否 | — | MinIO 中的随机对象键 |
| `file_name` | `VARCHAR(255)` | 否 | — | 清理路径等信息后的展示文件名 |
| `mime` | `VARCHAR(100)` | 否 | — | 依据文件内容识别的 MIME 类型 |
| `size_bytes` | `BIGINT` | 否 | — | 文件字节数 |
| `sha256` | `CHAR(64)` | 否 | — | 文件内容的 SHA-256 摘要，64 位十六进制字符串 |
| `status` | `TINYINT` | 否 | `0` | 0 待上传，1 就绪，2 已绑定，3 已删除（预留） |
| `created_at` | `DATETIME(3)` | 否 | `CURRENT_TIMESTAMP(3)` | 创建附件记录的时间 |

| 索引名 | 类型 | 索引列（从左到右） | 用途 |
| --- | --- | --- | --- |
| `PRIMARY` | 主键 | `id` | 按附件 ID 查找、锁定或下载附件 |
| `uk_attachments_object_key` | 唯一 | `object_key` | 防止两条记录使用相同的存储对象键 |
| `idx_attachments_message` | 普通 | `message_id` | 按消息 ID 批量查询已绑定的附件 |
| `fk_attachments_uploader` | 普通（自动补建） | `uploader_id` | 为上传者的外键检查提供索引 |

表级检查（`CHECK`）要求 `status IN (0, 1, 2, 3)`、`size_bytes >= 0`。

两个人都可以上传 `议程.pdf`，实际存储用不同的 `object_key`。`sha256` 也没有唯一约束，同一份文件可以由不同的人分别上传，各自拥有独立的访问权限。

`message_id` 上是普通索引，表结构允许多行指向同一条消息。当前发送接口一次只接收一个 `attachment_id`。要防止同一个附件被两条消息抢用，靠的是[发送事务对附件行加锁并检查绑定状态](#33-图片与文件)。

### 2.11 会话列表里的未读数怎么算

用户 8 登录后，看见“项目组”有 1 条未读。下面用一组示例数据还原这条会话摘要。

**会话表 `conversations`** 里，17 是单聊，42 是群聊。项目组的下一条序号是 104，最后一条消息的 ID 是 9005。

| id | type | name | owner_id | next_seq | last_message_id |
| --- | --- | --- | --- | --- | --- |
| 17 | 1 | NULL | NULL | 6 | 8970 |
| 42 | 2 | 项目组 | 3 | 104 | 9005 |

**成员表 `conversation_members`** 里，群主 3 已读到 103。用户 8 在第 98 条之后入群，已收到 103，但只读到 100。用户 12 在第 95 条之后退群，他的会话列表里已经没有这个群。

| conversation_id | user_id | role | joined_seq | left_seq | last_delivered_seq | last_read_seq |
| --- | --- | --- | --- | --- | --- | --- |
| 42 | 3 | 2 | 0 | NULL | 103 | 103 |
| 42 | 8 | 0 | 98 | NULL | 103 | 100 |
| 42 | 12 | 0 | 20 | 95 | 91 | 90 |

**消息表 `messages`** 里，项目组最近三条消息的全局 ID 不连续，会话序号 101、102、103 连续。最后一条消息关联的文件名要从 `attachments` 的第 71 号附件读取。

| id | conversation_id | sender_id | seq | msg_type | content |
| --- | --- | --- | --- | --- | --- |
| 9001 | 42 | 3 | 101 | 1 | `{"text":"会议改到周五上午十点。"}` |
| 9003 | 42 | 8 | 102 | 1 | `{"text":"我把议程发群里。"}` |
| 9005 | 42 | 8 | 103 | 3 | `{"attachment_id":"71"}` |

直接用 `103 - 100` 会算出 3 条未读，但 102 和 103 都是用户 8 自己发的。排除自己的消息，只剩群主发的第 101 条。对这组数据，`GET /api/v1/conversations` 的未读统计可以简化成下面的查询。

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

### 4.2 多节点领取、超时接管与重试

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

### 5.1 已经有 Outbox，为什么还要 Kafka？

一条百人群消息只需要发布一次，却可能需要查 100 次在线路由。若让 Outbox Worker 逐个通知成员，Redis 变慢时，后面的消息也只能留在 MySQL 里等。现在 [Worker](../server/internal/worker/outbox.go) 收到 Kafka 的写入确认就能结束这次发布，消费者可以稍后再逐个通知。代价是多了一次转发，排查延迟时也要分别看待发布任务和消费积压。

[默认配置](../server/config.example.yaml)下，各节点共用消费组 `im-dispatch-v1`，分担主题 `im.message.created` 上的事件。事件带消息 ID、会话 ID 和序号等信息，正文留在 MySQL。成员可能退群，连接也可能换到别的节点，所以[分发器](../server/internal/worker/dispatcher.go)处理事件时再查成员和路由。

### 5.2 同一会话的消息为什么还会乱序？

生产者用会话 ID 作 Kafka 的 Key。同一会话的事件即使进了同一个分区，也可能先收到 102，再收到 101。比如 101 先入库，第一次发布失败，另一个 Worker 趁它等待重试时把 102 发了出去。Kafka 按写入顺序交给消费者，聊天记录仍按 MySQL 分配的 `seq` 排列。发现跳号就从上一个连续序号补拉。

### 5.3 群消息发到一半失败了怎么办？

[消费者](../server/internal/infrastructure/kafka/kafka.go)处理完一条事件才提交消费位置（offset）。如果通知第 60 名成员时 Redis 报错，约一秒后会重新处理整条事件。已经收到通知的人可能再收到一次。即使所有通知都发完了，提交 offset 前进程退出，也可能发生同样的事。

服务端没有为每个收件人单独记录分发进度。重试只会重新读取原消息，接收端按消息 ID 合并重复推送。持续的数据库或 Redis 错误会拖住这个 Reader 负责的后续事件。离线成员则直接跳过，重新上线后从历史接口补齐。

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
