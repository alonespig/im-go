#include "models/ConversationFilterModel.h"
#include "models/ConversationModel.h"
#include "models/MessageModel.h"

#include <QtTest>

class MessageModelTest final : public QObject {
    Q_OBJECT

private slots:
    void mergesOutgoingByClientIdAndSortsByNumericSeq()
    {
        MessageModel model;
        ChatMessage later;
        later.clientMsgId = QStringLiteral("client-a");
        later.id = QStringLiteral("2");
        later.seq = QStringLiteral("10");
        later.senderId = QStringLiteral("1");
        later.text = QStringLiteral("later");
        later.state = MessageState::Accepted;
        model.upsert(later);

        ChatMessage pending;
        pending.clientMsgId = QStringLiteral("client-pending");
        pending.senderId = QStringLiteral("1");
        pending.text = QStringLiteral("pending");
        pending.state = MessageState::Pending;
        model.upsert(pending);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.index(0).data(MessageModel::SeqRole).toString(), QStringLiteral("10"));

        QVERIFY(model.updateAccepted(QStringLiteral("1"), QStringLiteral("client-pending"),
                                     QStringLiteral("3"), QStringLiteral("9")));
        QCOMPARE(model.index(0).data(MessageModel::SeqRole).toString(), QStringLiteral("9"));
        QCOMPARE(model.index(1).data(MessageModel::SeqRole).toString(), QStringLiteral("10"));
        QCOMPARE(static_cast<MessageState>(model.index(0).data(MessageModel::StateRole).toInt()),
                 MessageState::Accepted);
    }

    void updatesFailureAndProgressAndPreservesAttachmentMetadata()
    {
        MessageModel model;
        ChatMessage file;
        file.clientMsgId = QStringLiteral("file-1");
        file.senderId = QStringLiteral("1");
        file.kind = MessageKind::File;
        file.attachmentId = QStringLiteral("901");
        file.fileName = QStringLiteral("报告.pdf");
        file.fileSize = 2048;
        file.progress = 40;
        file.state = MessageState::Pending;
        model.upsert(file);
        QCOMPARE(model.index(0).data(MessageModel::KindRole).toInt(), static_cast<int>(MessageKind::File));
        QCOMPARE(model.index(0).data(MessageModel::FileNameRole).toString(), QStringLiteral("报告.pdf"));
        QVERIFY(model.updateProgress(QStringLiteral("1"), QStringLiteral("file-1"), 80));
        QCOMPARE(model.index(0).data(MessageModel::ProgressRole).toInt(), 80);
        QVERIFY(model.updateState(QStringLiteral("1"), QStringLiteral("file-1"), MessageState::Failed));
        QCOMPARE(model.index(0).data(MessageModel::ProgressRole).toInt(), -1);
    }

    void deduplicatesBySenderAndMovesAcceptedMessageInOrder()
    {
        MessageModel model;
        ChatMessage pending;
        pending.clientMsgId = QStringLiteral("shared-client-id");
        pending.senderId = QStringLiteral("1");
        pending.createdAt = QDateTime::currentDateTimeUtc();
        pending.state = MessageState::Pending;
        model.upsert(pending);

        ChatMessage remote = pending;
        remote.id = QStringLiteral("20");
        remote.seq = QStringLiteral("2");
        remote.senderId = QStringLiteral("2");
        remote.state = MessageState::Received;
        model.upsert(remote);
        QCOMPARE(model.rowCount(), 2);

        QVERIFY(model.updateAccepted(QStringLiteral("1"), QStringLiteral("shared-client-id"),
                                     QStringLiteral("21"), QStringLiteral("10")));
        QCOMPARE(model.index(0).data(MessageModel::SeqRole).toString(), QStringLiteral("2"));
        QCOMPARE(model.index(1).data(MessageModel::SeqRole).toString(), QStringLiteral("10"));
        QVERIFY(model.findBySenderClient(QStringLiteral("1"), QStringLiteral("shared-client-id")));
        QVERIFY(model.findBySenderClient(QStringLiteral("2"), QStringLiteral("shared-client-id")));

        ChatMessage duplicateHistory = pending;
        duplicateHistory.id = QStringLiteral("21");
        duplicateHistory.seq = QStringLiteral("10");
        duplicateHistory.state = MessageState::Received;
        model.upsert(duplicateHistory);
        QCOMPARE(static_cast<MessageState>(model.index(1).data(MessageModel::StateRole).toInt()),
                 MessageState::Accepted);
        QCOMPARE(model.rowCount(), 2);
    }

    void appliesDeliveredAndReadReceiptsMonotonically()
    {
        MessageModel model;
        for (int seq = 1; seq <= 2; ++seq) {
            ChatMessage message;
            message.id = QString::number(seq + 10);
            message.clientMsgId = QStringLiteral("out-%1").arg(seq);
            message.conversationId = QStringLiteral("7");
            message.senderId = QStringLiteral("1");
            message.seq = QString::number(seq);
            message.state = MessageState::Accepted;
            model.upsert(message);
        }
        QVERIFY(model.updateReceipt(QStringLiteral("7"), QStringLiteral("1"),
                                    QStringLiteral("1"), QStringLiteral("0")));
        QCOMPARE(static_cast<MessageState>(model.index(0).data(MessageModel::StateRole).toInt()),
                 MessageState::Delivered);
        QVERIFY(model.updateReceipt(QStringLiteral("7"), QStringLiteral("1"),
                                    QStringLiteral("2"), QStringLiteral("2")));
        QCOMPARE(static_cast<MessageState>(model.index(1).data(MessageModel::StateRole).toInt()),
                 MessageState::Read);
        QVERIFY(!model.updateReceipt(QStringLiteral("7"), QStringLiteral("1"),
                                     QStringLiteral("1"), QStringLiteral("1")));
        QCOMPARE(static_cast<MessageState>(model.index(1).data(MessageModel::StateRole).toInt()),
                 MessageState::Read);
    }

    void tracksTransfersPerMessageAndAttachment()
    {
        MessageModel model;
        ChatMessage upload;
        upload.clientMsgId = QStringLiteral("upload-1");
        upload.senderId = QStringLiteral("1");
        upload.kind = MessageKind::File;
        upload.fileName = QStringLiteral("report.pdf");
        upload.state = MessageState::Pending;
        upload.progress = 0;
        upload.transferDirection = TransferDirection::Upload;
        model.upsert(upload);
        QVERIFY(model.updateTransferProgress(QStringLiteral("1"), QStringLiteral("upload-1"),
                                             45, TransferDirection::Upload));
        QCOMPARE(model.index(0).data(MessageModel::ProgressRole).toInt(), 45);
        QVERIFY(model.updateTransferProgress(QStringLiteral("1"), QStringLiteral("upload-1"),
                                             100, TransferDirection::Upload));
        QCOMPARE(model.index(0).data(MessageModel::ProgressRole).toInt(), -1);
        QCOMPARE(static_cast<TransferDirection>(
                     model.index(0).data(MessageModel::TransferDirectionRole).toInt()),
                 TransferDirection::None);

        upload.id = QStringLiteral("20");
        upload.seq = QStringLiteral("2");
        upload.attachmentId = QStringLiteral("902");
        upload.state = MessageState::Received;
        upload.progress = -1;
        upload.transferDirection = TransferDirection::None;
        model.upsert(upload);
        QVERIFY(model.updateAttachmentTransfer(QStringLiteral("902"), 60,
                                               TransferDirection::Download));
        QCOMPARE(model.index(0).data(MessageModel::ProgressRole).toInt(), 60);
        QVERIFY(model.updateAttachmentThumbnail(QStringLiteral("902"),
                                                QStringLiteral("C:/cache/902.jpg")));
        QCOMPARE(model.index(0).data(MessageModel::ThumbnailPathRole).toString(),
                 QStringLiteral("C:/cache/902.jpg"));
    }

    void usesGroupNameAndFallbackWithoutInternalIds()
    {
        ConversationModel model;
        ConversationSummary group;
        group.id = QStringLiteral("8");
        group.type = 2;
        group.name = QStringLiteral("研发讨论");
        group.peerName = QStringLiteral("错误的兜底名称");
        ConversationSummary unnamed;
        unnamed.id = QStringLiteral("9");
        unnamed.type = 2;
        model.replace({group, unnamed});
        QCOMPARE(model.index(model.rowOf(QStringLiteral("8"))).data(ConversationModel::PeerNameRole).toString(),
                 QStringLiteral("研发讨论"));
        QCOMPARE(model.index(model.rowOf(QStringLiteral("9"))).data(ConversationModel::PeerNameRole).toString(),
                 QStringLiteral("未命名群聊"));
        QVERIFY(model.rowOf(QStringLiteral("9")) >= 0);
    }

    void ordersConversationsIncrementallyAndRejectsStalePreview()
    {
        ConversationModel model;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        ConversationSummary older;
        older.id = QStringLiteral("1");
        older.peerName = QStringLiteral("Older");
        older.lastSeq = 5;
        older.lastMessage = QStringLiteral("旧消息");
        older.lastMessageAt = now.addSecs(-60);
        ConversationSummary newer = older;
        newer.id = QStringLiteral("2");
        newer.peerName = QStringLiteral("Newer");
        newer.lastMessage = QStringLiteral("新消息");
        newer.lastMessageAt = now;
        model.replace({older, newer});
        QCOMPARE(model.index(0).data(ConversationModel::ConversationIdRole).toString(), QStringLiteral("2"));

        model.updatePreview(QStringLiteral("1"), QStringLiteral("刚收到"), now.addSecs(60), 1, QStringLiteral("6"));
        QCOMPARE(model.index(0).data(ConversationModel::ConversationIdRole).toString(), QStringLiteral("1"));
        QCOMPARE(model.index(0).data(ConversationModel::UnreadRole).toULongLong(), quint64(1));

        model.updatePreview(QStringLiteral("1"), QStringLiteral("乱序旧消息"), now, 1, QStringLiteral("4"));
        QCOMPARE(model.index(0).data(ConversationModel::PreviewRole).toString(), QStringLiteral("刚收到"));
        QCOMPARE(model.index(0).data(ConversationModel::UnreadRole).toULongLong(), quint64(1));

        model.markRead(QStringLiteral("1"), QStringLiteral("6"));
        QCOMPARE(model.index(0).data(ConversationModel::UnreadRole).toULongLong(), quint64(0));
        ConversationSummary stale = older;
        stale.lastMessage = QStringLiteral("过期摘要");
        stale.unreadCount = 0;
        model.replace({stale, newer});
        QCOMPARE(model.rowOf(QStringLiteral("1")) >= 0
                     ? model.index(model.rowOf(QStringLiteral("1"))).data(ConversationModel::PreviewRole).toString()
                     : QString(),
                 QStringLiteral("刚收到"));
        QCOMPARE(model.index(model.rowOf(QStringLiteral("1")))
                     .data(ConversationModel::UnreadRole).toULongLong(),
                 quint64(0));
    }

    void filtersConversationsByLocalNameAndPreview()
    {
        ConversationModel source;
        ConversationSummary first;
        first.id = QStringLiteral("1");
        first.peerName = QStringLiteral("Alice");
        first.lastMessage = QStringLiteral("实验报告已整理");
        ConversationSummary second = first;
        second.id = QStringLiteral("2");
        second.peerName = QStringLiteral("Bob");
        second.lastMessage = QStringLiteral("明天讨论");
        source.replace({first, second});

        ConversationFilterModel proxy;
        proxy.setSourceModel(&source);
        proxy.setFilterText(QStringLiteral("报告"));
        QCOMPARE(proxy.rowCount(), 1);
        QCOMPARE(proxy.index(0, 0).data(ConversationModel::ConversationIdRole).toString(), QStringLiteral("1"));
        proxy.setFilterText(QStringLiteral("bob"));
        QCOMPARE(proxy.index(0, 0).data(ConversationModel::ConversationIdRole).toString(), QStringLiteral("2"));
        proxy.setFilterText(QString());
        QCOMPARE(proxy.rowCount(), 2);
    }
};

QTEST_MAIN(MessageModelTest)
#include "tst_models.moc"
