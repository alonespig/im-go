# GoIM 共享接口与协议

本目录保存前后端共同遵循的 HTTP/WebSocket 契约。当前已实现到 M5 后端（在 M4 分布式路径上增加会话摘要、未读、送达/已读 ACK 与回执），详细请求与响应见 [`docs/API.md`](../docs/API.md)。后续里程碑继续补充群组与文件契约。

统一 JSON 响应：

```json
{
  "code": 0,
  "message": "ok",
  "data": {},
  "request_id": "请求标识"
}
```

所有数据库 ID 与会话 `seq` 在 JSON 中使用十进制字符串。完整路由表以服务端路由实现和 `docs/API.md` 为准。

当前阶段：M5 增量同步与回执后端；M6–M7 接口待按里程碑实现并补充契约。
