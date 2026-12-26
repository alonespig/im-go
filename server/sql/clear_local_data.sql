-- 仅供重置本机开发库。清除全部用户和聊天数据，保留表、外键及自增序号。
-- 在同一连接先执行 SET @goim_clear_database = '待清空的库名'，再在该库执行本脚本。
-- 未指定目标库或当前库不匹配时不删除任何行。执行出错应停止并回滚，禁止使用 --force。
-- 本脚本不清除对象存储、消息队列、Redis 或客户端本地缓存。
START TRANSACTION;
DELETE FROM message_outbox WHERE DATABASE() = @goim_clear_database;
DELETE FROM attachments WHERE DATABASE() = @goim_clear_database;
DELETE FROM messages WHERE DATABASE() = @goim_clear_database;
DELETE FROM conversation_members WHERE DATABASE() = @goim_clear_database;
DELETE FROM direct_pairs WHERE DATABASE() = @goim_clear_database;
DELETE FROM conversations WHERE DATABASE() = @goim_clear_database;
DELETE FROM friendships WHERE DATABASE() = @goim_clear_database;
DELETE FROM friend_requests WHERE DATABASE() = @goim_clear_database;
DELETE FROM user_sessions WHERE DATABASE() = @goim_clear_database;
DELETE FROM users WHERE DATABASE() = @goim_clear_database;
COMMIT;
SET @goim_clear_database = NULL;
