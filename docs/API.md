# GoIM HTTP 与 WebSocket API（M7 后端）

前缀统一为 `/api/v1`，JSON 使用 UTF-8 与 snake_case。除注册、登录、刷新及健康检查外，均需 `Authorization: Bearer <access_token>`。数据库 ID、会话序号与未读数在 JSON 中使用十进制字符串。

## 响应包络

成功：

```json
{
  "code": 0,
  "message": "ok",
  "data": {},
  "request_id": "请求标识"
}
```

失败时 `data` 固定为 `null`。已知业务码保留安全消息；未知错误统一为 `10002 / HTTP 500`，底层原因只进入内部日志。普通 JSON 请求体上限为 1 MiB，注册为 7 MiB，超限返回 `10007 / HTTP 413`。

列表统一使用：

```json
{
  "items": [],
  "page": 1,
  "page_size": 20,
  "total": 0
}
```

`page` 最大 1000000，`page_size` 范围 1–100。

## 认证与用户

| 方法 | 路径 | 请求 | 成功 |
| --- | --- | --- | --- |
| POST | `/auth/register` | `username`、`password`、必填 `avatar`（图片原始字节的标准 Base64）、可选 `nickname` | `201`，公开用户资料 |
| POST | `/auth/login` | `username`、`password`、可选 `device_id` | `user`、`access_token`、`refresh_token`、`expires_at` |
| POST | `/auth/refresh` | `refresh_token` | 轮换后的令牌对 |
| POST | `/auth/logout` | 当前 Bearer 会话 | `data: null` |
| GET | `/users/me` | — | 当前用户公开资料 |
| GET | `/users/search?q=&page=&page_size=` | `q` 1–64 字符 | 用户公开资料分页，不含密码哈希 |

Refresh token 每次刷新立即轮换；旧 token 或已吊销会话返回 `401`。

## 好友

### 发送申请

`POST /friends/requests`

```json
{"target_user_id":"2","remark":"项目同事"}
```

成功为 `201`。不能向自己申请，不能向不存在或禁用用户申请；已是好友返回 `13005`，存在任一方向的待处理申请返回 `13002`。

好友申请响应：

```json
{
  "id": "10",
  "requester_id": "1",
  "target_id": "2",
  "remark": "项目同事",
  "status": 0,
  "created_at": "2026-12-26T00:00:00Z",
  "updated_at": "2026-12-26T00:00:00Z"
}
```

列表响应额外包含 `requester` 与 `target` 的公开用户资料。状态：`0` 待处理、`1` 已接受、`2` 已拒绝、`3` 已取消。

### 查询与处理

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| GET | `/friends/requests?direction=received&status=0&page=1&page_size=20` | `direction` 为 `received`（默认）或 `sent`；`status` 可省略 |
| PATCH | `/friends/requests/{id}` | 请求体 `{"action":"accept"}`、`reject` 或 `cancel` |
| GET | `/friends?page=1&page_size=20` | 当前好友的公开资料分页 |
| DELETE | `/friends/{user_id}` | 删除无序好友对，重复删除保持幂等，返回 `data: null` |

接受与拒绝只能由目标用户操作，取消只能由申请人操作。接受操作在单个数据库事务内锁定申请、创建唯一友关系和更新状态；重复或并发处理只有一次成功，其余返回 `13007`。越权返回 `13004 / 403`。

## 会话

`POST /conversations/direct`

```json
{"peer_user_id":"2"}
```

双方必须为当前好友。事务检查友关系、按有序用户对查询唯一单聊；不存在时创建会话、`direct_pairs` 映射和两名成员的 `conversation_members` 记录。并发请求由唯一索引收敛到同一会话。

成功返回当前用户视角的会话摘要：

```json
{
  "id": "7",
  "type": 1,
  "name": null,
  "avatar_key": null,
  "owner_id": null,
  "peer": {},
  "joined_seq": "0",
  "last_seq": "0",
  "last_read_seq": "0",
  "unread_count": "0",
  "last_message_id": null,
  "last_message_at": null,
  "created_at": "2026-12-26T00:00:00Z",
  "updated_at": "2026-12-26T00:00:00Z"
}
```

`GET /conversations` 返回当前用户所有 `left_seq IS NULL` 会话，按最近消息时间倒序。每个元素含 `joined_seq`、`last_seq`（服务端 `next_seq - 1`）、`last_read_seq`、`unread_count`、`peer`、`last_message` 与 `last_message_at`。未读数定义：`seq > max(joined_seq, last_read_seq)` 且 `sender_id != 当前用户`。列表是全量摘要，Qt 周期对账需处理所有会话，不把单个分页误当完整集合。

## 群组与成员（M6）

| 方法 | 路径 | 请求 | 说明 |
| --- | --- | --- | --- |
| POST | `/conversations/group` | `name`、`member_ids` 字符串数组、可选 `avatar`（图片原始字节的标准 Base64） | 201 返回群会话摘要，至少邀请 1 人，成员总数不超过 100 |
| GET | `/conversations/{id}/avatar` | — | 仅当前群成员可读取群头像图片，未设置时返回文件不存在 |
| GET | `/conversations/{id}/members` | — | 当前成员可查询，返回 `user_id/username/nickname/avatar_key/role/joined_seq` |
| POST | `/conversations/{id}/members` | `member_ids` | 群主或管理员邀请；已在群成员幂等跳过 |
| DELETE | `/conversations/{id}/members/{uid}` | — | `uid=自己` 为退群，否则为移除；群主不能未转让直接退出 |
| PATCH | `/conversations/{id}/members/{uid}` | `{"role":0}` 或 `{"role":1}` | 仅群主可设置/取消管理员 |

创建群聊的 JSON 上限为 7 MiB，头像不超过 5 MiB，格式与尺寸限制同注册头像。群头像由服务端写入 MinIO，建群失败时尝试清理新对象。创建结果与会话列表的 `avatar_key` 用于区分版本，客户端通过群头像接口取图。省略 `avatar` 时使用成员头像拼图，旧群无需迁移。

建群时被选人必须是创建者的有效好友。群主或管理员邀请新成员时只认邀请人本人的好友，已在群的成员跳过。若混入非好友，整批请求返回 `13001 / HTTP 403`，不会部分加入。群成员的 `avatar_key` 为空时只显示姓名，有值时按用户 ID 下载头像。

角色值：`0` 普通成员、`1` 管理员、`2` 群主。普通成员只能自己退群；管理员可以移除普通成员，不能移除群主或同级管理员；群主可移除管理员与普通成员。创建群时全部成员 `joined_seq=0`。

邀请时在会话行锁下将新成员 `joined_seq` 设为当时 `next_seq-1`，`last_delivered_seq` 与 `last_read_seq` 同样初始化到该边界，因此看不到入群前消息。退出/移除写入 `left_seq=next_seq-1`，立即撤销历史、发送、ACK 与成员列表权限。重新邀请已退出成员会重置到新的加入边界，不恢复旧历史缓存。

群内每个可见 seq 仍由 `MessageService` 在会话行锁下连续分配；群成员发送只校验当前成员身份，不要求好友关系。群聊历史、未读、ACK、Outbox 与单聊共用同一套消息事实源和跨节点分发链路。

## 文件附件（M7 后端）

### 用户头像

注册只提交一次 JSON，请求体上限为 7 MiB。`avatar` 不包含 data URL 前缀。缺少头像、图片无法解码或 MinIO 写入失败时不创建账号。图片限制与更换头像相同，单边不超过 12000 像素，像素总数不超过 4000 万。服务端写入 `avatars/registration/{uuid}.{ext}` 后，将对象 Key 与账号一起入库，入库失败时尝试清理对象。成功返回带 `avatar_key` 的用户资料，不自动登录。客户端与服务端需一起升级。

- `POST /users/me/avatar`：需 Bearer 会话，`multipart/form-data` 字段 `file`。仅接受内容探测为 PNG、JPEG、GIF、WebP 的真实图片，最大 5 MiB；服务端生成 `avatars/{uid}/{uuid}.{ext}` 随机对象 Key，写入既有 MinIO Bucket 后更新 `users.avatar_key`，旧头像在新 Key 更新成功后补偿删除。
- `GET /users/{id}/avatar`：已登录用户可读取指定用户头像，经 Go 服务端鉴权代理输出 `Content-Type`、`Content-Length` 与 `nosniff`，不暴露对象 Key、MinIO 地址或凭据。未设置头像返回文件不存在错误，客户端只显示名称。

### 上传

`POST /files/upload`，`Authorization: Bearer`，`multipart/form-data` 字段名固定为 `file`。

- 图片上限 10 MiB，普通文件上限 20 MiB；空文件、无效文件名、声明为图片但内容不是 PNG/JPEG/GIF/WebP、可执行内容均拒绝。
- 服务端读取到受限临时文件，同时计算真实字节数与 SHA-256；MIME 以内容探测结果为准，不信任客户端扩展名。
- 对象 Key 使用服务端随机 UUID，不使用原始文件名或路径。数据库先写 `pending`，对象上传成功后再标记 `ready`；任一步失败删除刚创建的 pending 元数据，并在已写对象时补偿删除该随机 Key。
- 返回 `201` 附件 DTO：`id/file_name/mime/size_bytes/sha256/status/created_at`，`size_bytes` 与 `id` 为字符串，不返回 `object_key` 或 MinIO 凭据。

### 发送与下载

图片/文件消息内容为 `{"attachment_id":"901"}`。发送事务锁定附件，只允许上传者绑定本人 `ready` 且 `message_id IS NULL` 的附件；绑定与消息、Outbox 同事务提交，失败整体回滚。同一附件已经绑定时返回 `17006`；同一消息 UUID/正文重试由消息幂等逻辑返回原消息。

写入契约保持不变，客户端不能提交文件名称或 MIME。所有读取路径（HTTP 历史、会话摘要最后一条消息、WebSocket `message.push`）为已绑定附件消息追加只读 `attachment` 字段：

```json
{
  "attachment": {
    "id": "901",
    "file_name": "单无人机实验报告_v2.0.pdf",
    "mime": "application/pdf",
    "size_bytes": "1742822"
  }
}
```

服务端按消息 ID 批量查询 `status=bound` 且 `message_id` 相同的附件，不返回 `object_key`、对象 URL、SHA-256 或 MinIO 凭据；未绑定或绑定关系不一致的元数据不会进入响应。

`GET /files/{id}/download`

- 已就绪但未绑定的对象只允许上传者下载；已绑定对象要求当前用户是消息会话 `left_seq IS NULL` 且 `seq > joined_seq` 的有效成员。
- Go 服务端通过 MinIO SDK 打开对象并流式代理，设置 `Content-Type`、`Content-Length`、`X-Content-Type-Options: nosniff` 与 ASCII/UTF-8 安全 `Content-Disposition`，不向 Qt 暴露 MinIO 地址或凭据。
- MinIO 使用 `server/config.yaml` 的 endpoint/access_key/secret_key/bucket/use_ssl。应用不会自动创建 Bucket、修改策略或删除既有对象；补偿仅针对本次刚生成的 pending UUID Key。

## 消息历史与增量补拉

`GET /conversations/{id}/messages?after_seq=&before_seq=&limit=50`

- `after_seq` 用于向前增量补拉，返回 `seq > after_seq` 的升序消息；`before_seq` 用于加载更早历史，返回 `seq < before_seq`；两者互斥。
- 两者均省略时返回最近一页；默认 50 条，最大 100 条。
- 当前用户必须是 `left_seq IS NULL` 的有效成员，查询同时受 `joined_seq` 可见边界约束。
- 响应使用游标页：`{"items":[],"has_more":false,"next_seq":"0"}`；`items` 始终按 `seq` 升序。

消息 DTO：

```json
{
  "id": "10086",
  "conversation_id": "7",
  "sender_id": "1",
  "client_msg_id": "550e8400-e29b-41d4-a716-446655440000",
  "seq": "1",
  "msg_type": 1,
  "content": {"text": "你好"},
  "created_at": "2026-12-26T00:00:00Z"
}
```

文本消息正文对象只允许 `text` 字段且 UTF-8 不超过 8 KiB；图片/文件消息的写入正文只允许 `attachment_id`，并由 M7 附件绑定流程校验。

图片/文件历史消息示例：

```json
{
  "id": "10087",
  "conversation_id": "7",
  "sender_id": "1",
  "client_msg_id": "550e8400-e29b-41d4-a716-446655440001",
  "seq": "2",
  "msg_type": 3,
  "content": {"attachment_id": "901"},
  "attachment": {
    "id": "901",
    "file_name": "单无人机实验报告_v2.0.pdf",
    "mime": "application/pdf",
    "size_bytes": "1742822"
  },
  "created_at": "2026-12-26T00:00:00Z"
}
```

`attachment` 是可选的向后兼容读取扩展。旧消息没有合法元数据时省略该字段，客户端不得用附件 ID 冒充文件名。

## WebSocket 实时协议（M3）

连接地址为 `/ws`（本地 `ws://`，部署使用 `wss://`）。握手请求必须带 `Authorization: Bearer <access_token>`；无效认证在升级前返回统一 HTTP 401 JSON。

客户端消息包：

```json
{
  "v": 1,
  "type": "message.send",
  "request_id": "r1",
  "data": {
    "client_msg_id": "550e8400-e29b-41d4-a716-446655440000",
    "conversation_id": "7",
    "msg_type": "text",
    "content": {"text": "你好"}
  }
}
```

连接成功并注册本地 Hub 后，服务端首先发送：

```json
{
  "v": 1,
  "type": "auth.ready",
  "data": {
    "uid": "1",
    "node_id": "node-01",
    "conn_id": "连接 UUID",
    "server_time": "2026-12-26T00:00:00.000Z"
  }
}
```

消息提交成功后，发送方收到与原 `request_id` 关联的 `message.accepted`：

```json
{
  "v": 1,
  "type": "message.accepted",
  "request_id": "r1",
  "data": {
    "client_msg_id": "550e8400-e29b-41d4-a716-446655440000",
    "conversation_id": "7",
    "message_id": "10086",
    "seq": "1",
    "created_at": "2026-12-26T00:00:00Z"
  }
}
```

同一用户在本节点重新连接会关闭旧连接。其他当前在线成员收到 `message.push`，`data` 与消息 DTO 相同。M4 运行时统一采用 `messages + outbox` 提交 → Outbox Worker → Kafka `im.message.created` → 消费组手动提交 → 查询 MySQL 权威消息与成员 → Redis route/PubSub → 目标节点 Hub。M3 的同节点直接推送只在显式不装配 Router 的协议单元测试中保留，生产装配不会走双路。

发送失败返回 `error`：

```json
{
  "v": 1,
  "type": "error",
  "request_id": "r1",
  "data": {"code": 15001, "message": "client message id conflicts with an existing message", "retryable": false}
}
```

`message.send` 使用规范小写 UUID，去重键为 `(sender_id, client_msg_id)`。相同 UUID、同会话、同类型、同正文重试返回原 `message_id/seq`；任一字段不同返回 `15001`。同一用户发送限流初值为 20 条/秒。服务端约每 30 秒发送 Ping 控制帧，65 秒未收到 Pong 读超时；单连接写队列有界，慢连接被关闭后由客户端重连和服务端补拉恢复。

### 送达、已读与游标

客户端在 SQLite 已提交连续消息后发送：

```json
{"v":1,"type":"message.delivered","request_id":"ack-1","data":{"conversation_id":"7","through_seq":"2"}}
```

用户实际阅读并持久化后发送：

```json
{"v":1,"type":"message.read","request_id":"ack-2","data":{"conversation_id":"7","through_seq":"2"}}
```

服务端锁定会话行并单调推进 `last_delivered_seq`/`last_read_seq`，保持 `joined_seq <= last_read_seq <= last_delivered_seq <= next_seq-1`。乱序较小 ACK 不降低游标；`through_seq` 超过当前可见上界返回参数错误；`read` 会同时确保 delivered 不小于 read。当前成员收到：

```json
{
  "v": 1,
  "type": "receipt.changed",
  "data": {
    "conversation_id": "7",
    "user_id": "2",
    "delivered_seq": "2",
    "read_seq": "2"
  }
}
```

回执通知走 Redis Pub/Sub，离线成员跳过并在下次 `GET /conversations` 获取服务端聚合状态。服务端游标不是新设备本地 SQLite 连续游标的替代品；Qt 必须先从消息接口补齐并提交本地数据。

Redis 键与频道：`im:route:{uid}`（90s TTL，心跳比较 `conn_id` 后 30s 续租）、`im:node:{node_id}`（90s TTL，`SET NX` 防止同名活跃实例覆盖）、`im:notify:{node_id}`、`im:kick:{node_id}`。新连接替换跨节点旧路由时向旧节点发布 kick；旧连接心跳或退出均用 Lua 比较 `conn_id`，不能删除或续租新路由。登出吊销 session 后仅踢除 `session_id` 匹配的当前实时连接。

WebSocket 连接最晚在当前 JWT 或认证会话到期时关闭；空闲连接每 30 秒复验账号、会话与路由，业务帧处理前立即复验。认证失效、路由不再匹配或无法确认所有权时关闭连接，不再处理新业务帧。客户端沿用原有重连及 HTTP 鉴权失败后的 Token 刷新流程，不引入新协议类型。

Outbox 使用 `SELECT ... FOR UPDATE SKIP LOCKED`（READ COMMITTED）领取，租约 30 秒；发布 attempts=1 起，失败后按 1/2/4/8/16/32/60 秒上限加 0–25% 抖动重试，第 11 次失败保留为 `failed(3)`，发布成功必须同时匹配 `claim_token` 才写 `published(2)`。Kafka 消费者使用同一 group，`FetchMessage` 后仅在数据库查询、Redis 路由与 Pub/Sub 通知成功时手动提交 offset；离线用户没有 route 时直接跳过并由后续同步恢复。

## 当前错误码补充

| 码 | HTTP | 含义 |
| --- | --- | --- |
| 10007 | 413 | JSON 请求体超限（普通 1 MiB，注册 7 MiB） |
| 13002 | 409 | 已存在待处理好友申请 |
| 13004 | 403 | 无权处理该好友申请 |
| 13005 | 409 | 已是好友 |
| 13006 | 400 | 不能向自己发送好友申请 |
| 13007 | 409 | 好友申请已被处理 |
| 14004 | 403 | 非好友不能创建单聊 |

客户端图片缩略图/文件进度/下载 UI、真实 MinIO 隔离集成、完整群管理 UI 与 M8 故障演练仍待继续。
