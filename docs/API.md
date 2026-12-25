# GoIM HTTP API（M2）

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

失败时 `data` 固定为 `null`。已知业务码保留安全消息；未知错误统一为 `10002 / HTTP 500`，底层原因只进入内部日志。JSON 请求体上限为 1 MiB，超限返回 `10007 / HTTP 413`。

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
| POST | `/auth/register` | `username`、`password`、可选 `nickname` | `201`，公开用户资料 |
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

## 当前错误码补充

| 码 | HTTP | 含义 |
| --- | --- | --- |
| 10007 | 413 | JSON 请求体超过 1 MiB |
| 13002 | 409 | 已存在待处理好友申请 |
| 13004 | 403 | 无权处理该好友申请 |
| 13005 | 409 | 已是好友 |
| 13006 | 400 | 不能向自己发送好友申请 |
| 13007 | 409 | 好友申请已被处理 |
| 14004 | 403 | 非好友不能创建单聊 |

好友申请、会话与消息的 WebSocket 消息协议在 M3 实现并同步更新本文件。
