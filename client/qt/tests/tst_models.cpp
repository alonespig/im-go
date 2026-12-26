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

        QVERIFY(model.updateAccepted(QStringLiteral("client-pending"), QStringLiteral("3"), QStringLiteral("9")));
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
        QVERIFY(model.updateProgress(QStringLiteral("file-1"), 80));
        QCOMPARE(model.index(0).data(MessageModel::ProgressRole).toInt(), 80);
        QVERIFY(model.updateState(QStringLiteral("file-1"), MessageState::Failed));
        QCOMPARE(model.index(0).data(MessageModel::ProgressRole).toInt(), -1);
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
        QCOMPARE(model.index(0).data(ConversationModel::PeerNameRole).toString(),
                 QStringLiteral("研发讨论"));
        QCOMPARE(model.index(1).data(ConversationModel::PeerNameRole).toString(),
                 QStringLiteral("未命名群聊"));
        QCOMPARE(model.rowOf(QStringLiteral("9")), 1);
    }
};

QTEST_MAIN(MessageModelTest)
#include "tst_models.moc"
