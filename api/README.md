# GoIM 共享接口与协议

本目录保存前后端共同遵循的 HTTP/WebSocket 契约。当前已实现到 M7 后端（M4 分布式路径、M5 同步回执、M6 群组与 M7 附件上传/鉴权流式下载），详细请求与响应见 [`docs/API.md`](../docs/API.md)。最终端到端验收记录在 M8 继续补充。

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

当前阶段：M7 附件后端；客户端附件 UI、真实 MinIO 与最终系统验收待继续。
