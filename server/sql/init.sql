-- GoIM database schema (MySQL 8.0+)
-- Usage:
--   mysql --default-character-set=utf8mb4 -u root -p distributed_im < sql/init.sql
-- The database itself must exist before running this script.
-- All statements are idempotent (CREATE TABLE IF NOT EXISTS); no existing data
-- is removed or modified by this script. All timestamps are stored in UTC as
-- DATETIME(3). IDs are BIGINT UNSIGNED; conversation seq values are signed
-- BIGINT and stay well below 2^63.

SET NAMES utf8mb4;

-- 1. users
CREATE TABLE IF NOT EXISTS users (
    id            BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    username      VARCHAR(32)     NOT NULL,
    password_hash VARCHAR(255)    NOT NULL,
    nickname      VARCHAR(64)     NOT NULL,
    avatar_key    VARCHAR(255)    NULL,
    status        TINYINT         NOT NULL DEFAULT 1,
    created_at    DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at    DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (id),
    UNIQUE KEY uk_users_username (username),
    CONSTRAINT chk_users_status CHECK (status IN (0, 1))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 2. user_sessions
CREATE TABLE IF NOT EXISTS user_sessions (
    id           BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    user_id      BIGINT UNSIGNED NOT NULL,
    device_id    VARCHAR(64)     NOT NULL,
    refresh_hash CHAR(64)        NOT NULL,
    expires_at   DATETIME(3)     NOT NULL,
    revoked_at   DATETIME(3)     NULL,
    created_at   DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (id),
    UNIQUE KEY uk_user_sessions_refresh_hash (refresh_hash),
    KEY idx_user_sessions_user_revoked (user_id, revoked_at),
    CONSTRAINT fk_user_sessions_user FOREIGN KEY (user_id) REFERENCES users (id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 3. friend_requests
-- pending_pair is a stored generated column that is non-NULL only for pending
-- requests; its unique index prevents duplicate pending requests for the same
-- unordered user pair. Self requests are rejected by chk_friend_requests_no_self.
CREATE TABLE IF NOT EXISTS friend_requests (
    id           BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    requester_id BIGINT UNSIGNED NOT NULL,
    target_id    BIGINT UNSIGNED NOT NULL,
    remark       VARCHAR(255)    NOT NULL DEFAULT '',
    status       TINYINT         NOT NULL DEFAULT 0,
    created_at   DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at   DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    pending_pair VARCHAR(64) GENERATED ALWAYS AS (
        IF(status = 0, CONCAT(LEAST(requester_id, target_id), ':', GREATEST(requester_id, target_id)), NULL)
    ) STORED,
    PRIMARY KEY (id),
    UNIQUE KEY uk_friend_requests_pending_pair (pending_pair),
    KEY idx_friend_requests_target_status_created (target_id, status, created_at),
    KEY idx_friend_requests_requester_status_created (requester_id, status, created_at),
    CONSTRAINT fk_friend_requests_requester FOREIGN KEY (requester_id) REFERENCES users (id),
    CONSTRAINT fk_friend_requests_target FOREIGN KEY (target_id) REFERENCES users (id),
    CONSTRAINT chk_friend_requests_no_self CHECK (requester_id <> target_id),
    CONSTRAINT chk_friend_requests_status CHECK (status IN (0, 1, 2, 3))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 4. friendships (one row per unordered pair, user_low_id < user_high_id)
CREATE TABLE IF NOT EXISTS friendships (
    user_low_id  BIGINT UNSIGNED NOT NULL,
    user_high_id BIGINT UNSIGNED NOT NULL,
    created_at   DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (user_low_id, user_high_id),
    KEY idx_friendships_high_low (user_high_id, user_low_id),
    CONSTRAINT fk_friendships_low FOREIGN KEY (user_low_id) REFERENCES users (id),
    CONSTRAINT fk_friendships_high FOREIGN KEY (user_high_id) REFERENCES users (id),
    CONSTRAINT chk_friendships_order CHECK (user_low_id < user_high_id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 5. conversations
-- last_message_id intentionally has no foreign key to avoid a circular
-- dependency with messages.
CREATE TABLE IF NOT EXISTS conversations (
    id              BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    type            TINYINT         NOT NULL,
    name            VARCHAR(64)     NULL,
    avatar_key      VARCHAR(255)    NULL,
    owner_id        BIGINT UNSIGNED NULL,
    next_seq        BIGINT          NOT NULL DEFAULT 1,
    last_message_id BIGINT UNSIGNED NULL,
    last_message_at DATETIME(3)     NULL,
    created_at      DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at      DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (id),
    KEY idx_conversations_owner (owner_id),
    CONSTRAINT fk_conversations_owner FOREIGN KEY (owner_id) REFERENCES users (id),
    CONSTRAINT chk_conversations_type CHECK (type IN (1, 2)),
    CONSTRAINT chk_conversations_next_seq CHECK (next_seq >= 1)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 6. direct_pairs (unique direct conversation per unordered user pair)
CREATE TABLE IF NOT EXISTS direct_pairs (
    user_low_id     BIGINT UNSIGNED NOT NULL,
    user_high_id    BIGINT UNSIGNED NOT NULL,
    conversation_id BIGINT UNSIGNED NOT NULL,
    PRIMARY KEY (user_low_id, user_high_id),
    UNIQUE KEY uk_direct_pairs_conversation (conversation_id),
    CONSTRAINT fk_direct_pairs_low FOREIGN KEY (user_low_id) REFERENCES users (id),
    CONSTRAINT fk_direct_pairs_high FOREIGN KEY (user_high_id) REFERENCES users (id),
    CONSTRAINT fk_direct_pairs_conversation FOREIGN KEY (conversation_id) REFERENCES conversations (id),
    CONSTRAINT chk_direct_pairs_order CHECK (user_low_id < user_high_id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 7. conversation_members
-- Current members have left_seq IS NULL. Cursors satisfy
-- joined_seq <= last_read_seq <= last_delivered_seq.
CREATE TABLE IF NOT EXISTS conversation_members (
    conversation_id    BIGINT UNSIGNED NOT NULL,
    user_id            BIGINT UNSIGNED NOT NULL,
    role               TINYINT         NOT NULL DEFAULT 0,
    joined_seq         BIGINT          NOT NULL DEFAULT 0,
    left_seq           BIGINT          NULL,
    last_delivered_seq BIGINT          NOT NULL DEFAULT 0,
    last_read_seq      BIGINT          NOT NULL DEFAULT 0,
    mute               TINYINT         NOT NULL DEFAULT 0,
    joined_at          DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at         DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (conversation_id, user_id),
    KEY idx_conversation_members_user_left_conv (user_id, left_seq, conversation_id),
    CONSTRAINT fk_conversation_members_conversation FOREIGN KEY (conversation_id) REFERENCES conversations (id),
    CONSTRAINT fk_conversation_members_user FOREIGN KEY (user_id) REFERENCES users (id),
    CONSTRAINT chk_conversation_members_role CHECK (role IN (0, 1, 2)),
    CONSTRAINT chk_conversation_members_mute CHECK (mute IN (0, 1)),
    CONSTRAINT chk_conversation_members_cursors CHECK (
        joined_seq <= last_read_seq AND last_read_seq <= last_delivered_seq
    )
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 8. messages
-- Deduplication is (sender_id, client_msg_id); ordering within a conversation
-- is (conversation_id, seq).
CREATE TABLE IF NOT EXISTS messages (
    id              BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    conversation_id BIGINT UNSIGNED NOT NULL,
    sender_id       BIGINT UNSIGNED NOT NULL,
    client_msg_id   CHAR(36)        NOT NULL,
    seq             BIGINT          NOT NULL,
    msg_type        TINYINT         NOT NULL,
    content         JSON            NOT NULL,
    created_at      DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (id),
    UNIQUE KEY uk_messages_sender_client_msg (sender_id, client_msg_id),
    UNIQUE KEY uk_messages_conversation_seq (conversation_id, seq),
    KEY idx_messages_conversation_created (conversation_id, created_at),
    CONSTRAINT fk_messages_conversation FOREIGN KEY (conversation_id) REFERENCES conversations (id),
    CONSTRAINT fk_messages_sender FOREIGN KEY (sender_id) REFERENCES users (id),
    CONSTRAINT chk_messages_seq CHECK (seq >= 1),
    CONSTRAINT chk_messages_type CHECK (msg_type IN (1, 2, 3, 4))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 9. message_outbox
-- One outbox row per message, inserted in the same transaction as the message.
-- status: 0 pending, 1 publishing, 2 published, 3 failed.
CREATE TABLE IF NOT EXISTS message_outbox (
    event_id        CHAR(36)        NOT NULL,
    message_id      BIGINT UNSIGNED NOT NULL,
    conversation_id BIGINT UNSIGNED NOT NULL,
    event_type      VARCHAR(48)     NOT NULL,
    payload         JSON            NOT NULL,
    status          TINYINT         NOT NULL DEFAULT 0,
    attempts        INT             NOT NULL DEFAULT 0,
    next_retry_at   DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    lease_until     DATETIME(3)     NULL,
    claim_token     CHAR(36)        NULL,
    created_at      DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    published_at    DATETIME(3)     NULL,
    PRIMARY KEY (event_id),
    UNIQUE KEY uk_message_outbox_message (message_id),
    KEY idx_message_outbox_status_next_retry (status, next_retry_at),
    KEY idx_message_outbox_status_lease (status, lease_until),
    CONSTRAINT fk_message_outbox_message FOREIGN KEY (message_id) REFERENCES messages (id),
    CONSTRAINT fk_message_outbox_conversation FOREIGN KEY (conversation_id) REFERENCES conversations (id),
    CONSTRAINT chk_message_outbox_status CHECK (status IN (0, 1, 2, 3)),
    CONSTRAINT chk_message_outbox_attempts CHECK (attempts >= 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;

-- 10. attachments
-- status: 0 pending, 1 ready, 2 bound, 3 deleted.
CREATE TABLE IF NOT EXISTS attachments (
    id          BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    uploader_id BIGINT UNSIGNED NOT NULL,
    message_id  BIGINT UNSIGNED NULL,
    object_key  VARCHAR(255)    NOT NULL,
    file_name   VARCHAR(255)    NOT NULL,
    mime        VARCHAR(100)    NOT NULL,
    size_bytes  BIGINT          NOT NULL,
    sha256      CHAR(64)        NOT NULL,
    status      TINYINT         NOT NULL DEFAULT 0,
    created_at  DATETIME(3)     NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (id),
    UNIQUE KEY uk_attachments_object_key (object_key),
    KEY idx_attachments_message (message_id),
    CONSTRAINT fk_attachments_uploader FOREIGN KEY (uploader_id) REFERENCES users (id),
    CONSTRAINT fk_attachments_message FOREIGN KEY (message_id) REFERENCES messages (id),
    CONSTRAINT chk_attachments_status CHECK (status IN (0, 1, 2, 3)),
    CONSTRAINT chk_attachments_size CHECK (size_bytes >= 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
