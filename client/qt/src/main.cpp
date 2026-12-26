#include "controllers/AuthController.h"
#include "controllers/ChatController.h"
#include "controllers/SocialController.h"
#include "managers/AvatarManager.h"
#include "managers/SessionManager.h"
#include "managers/SoundManager.h"
#include "managers/SyncManager.h"
#include "managers/ThumbnailManager.h"
#include "models/ConversationModel.h"
#include "models/MessageModel.h"
#include "network/HttpClient.h"
#include "network/ServerAddress.h"
#include "network/WsClient.h"
#include "protocol/FileNames.h"
#include "protocol/Protocol.h"
#include "storage/LocalStore.h"
#include "ui/LoginWindow.h"
#include "ui/MainWindow.h"
#include "ui/ContactsDialog.h"
#include "ui/GroupDialog.h"
#include "ui/ImagePreviewDialog.h"
#include "ui/SettingsDialog.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include "ui/Theme.h"
#include <QFileInfo>
#include <QFileDialog>
#include <QDesktopServices>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

namespace {
bool editServer(QWidget *parent, const QString &file, QUrl &address)
{
    QInputDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("服务器设置"));
    dialog.setLabelText(QStringLiteral("服务器地址（例如 https://im.example.com）"));
    dialog.setTextValue(address.toString());
    dialog.setMinimumWidth(400);
    dialog.setOkButtonText(parent ? QStringLiteral("保存并重启") : QStringLiteral("保存"));
    dialog.setCancelButtonText(QStringLiteral("取消"));
    while (dialog.exec() == QDialog::Accepted) {
        const auto value = ServerAddress::parse(dialog.textValue());
        if (value.isEmpty()) {
            dialog.setLabelText(QStringLiteral("请填写有效的 HTTP(S) 地址，不含账号、参数或片段"));
            continue;
        }
        if (!ServerAddress::save(file, value)) {
            QMessageBox::warning(parent, dialog.windowTitle(), QStringLiteral("无法保存，请检查安装目录写入权限。"));
            return false;
        }
        address = value;
        return true;
    }
    return false;
}
}

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("GoIM"));
    application.setOrganizationName(QStringLiteral("GoIM"));

    Theme::apply();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("IM-Go Qt 桌面客户端"));
    parser.addHelpOption();
    QCommandLineOption serverOption(QStringList{QStringLiteral("s"), QStringLiteral("server")},
                                    QStringLiteral("IM-Go 服务端地址"), QStringLiteral("url"));
    parser.addOption(serverOption);
    parser.process(application);

    const auto serverFile = QCoreApplication::applicationDirPath() + QStringLiteral("/server.ini");
    QUrl baseUrl = ServerAddress::load(serverFile, parser.isSet(serverOption) ? parser.value(serverOption) : QString());
    if (baseUrl.isEmpty()) {
        if (parser.isSet(serverOption)) {
            QMessageBox::critical(nullptr, application.applicationDisplayName(), QStringLiteral("--server 地址无效"));
            return 2;
        }
        if (!editServer(nullptr, serverFile, baseUrl))
            return 2;
    }
    application.setApplicationName(ServerAddress::storageName(baseUrl));

    HttpClient http(baseUrl);
    WsClient realtime(baseUrl);
    SessionManager session;
    AuthController auth(&http, &session);
    LocalStore localStore;
    ChatController chat(&realtime, &http, &localStore, &session);
    SyncManager sync(&http, &realtime, &localStore, &session);
    SocialController social(&http, &session);
    ConversationModel conversations;
    MessageModel messages;
    LoginWindow loginWindow;
    QObject::connect(&loginWindow, &LoginWindow::serverSettingsRequested, &loginWindow, [&]() {
        auto address = baseUrl;
        if (!editServer(&loginWindow, serverFile, address) || address == baseUrl)
            return;
        // 启动新进程重新建立 HTTP、WebSocket 与本地存储，避免复用旧会话。
        if (QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList{}))
            application.quit();
        else
            loginWindow.showMessage(QStringLiteral("已保存服务器地址，请手动重启客户端。"), true);
    });
    MainWindow mainWindow(&conversations, &messages);
    ContactsDialog contactsDialog(&social, &mainWindow);
    mainWindow.setContactsWorkspace(&contactsDialog);
    QObject::connect(&social, &SocialController::pendingCountChanged, &mainWindow, &MainWindow::setPendingCount);
    GroupDialog groupDialog(&social, &session, &mainWindow);
    SettingsDialog settingsDialog(&mainWindow);
    ImagePreviewDialog imagePreviewDialog(&mainWindow);
    ThumbnailManager thumbnails;
    SoundManager sounds;
    AvatarManager avatars(&http, &session);
    bool firstRealtimeReady = true;
    auto prepareVisibleImages = [&]() {
        for (int row = 0; row < messages.rowCount(); ++row) {
            const QModelIndex index = messages.index(row, 0);
            if (static_cast<MessageKind>(index.data(MessageModel::KindRole).toInt()) != MessageKind::Image)
                continue;
            const QString attachmentId = index.data(MessageModel::AttachmentIdRole).toString();
            if (!parseDecimalId(attachmentId))
                continue;
            const QString localPath = index.data(MessageModel::LocalPathRole).toString();
            if (!localPath.isEmpty() && QFileInfo::exists(localPath)) {
                thumbnails.request(attachmentId, localPath, chat.cachedThumbnailPath(attachmentId));
            } else {
                chat.cacheAttachmentForPreview(attachmentId,
                                               index.data(MessageModel::FileNameRole).toString());
            }
        }
    };
    auto requestMessageAvatars = [&]() {
        QSet<QString> requested;
        for (int row = 0; row < messages.rowCount(); ++row) {
            const QString userId = messages.index(row, 0).data(MessageModel::SenderIdRole).toString();
            if (parseDecimalId(userId) && !requested.contains(userId)) {
                requested.insert(userId);
                avatars.request(userId);
            }
        }
    };
    auto acknowledgeConversation = [&](const QString &conversationId, bool markRead) {
        if (!localStore.isOpen() || !realtime.isReady() || conversationId.isEmpty())
            return;
        const QString cursor = localStore.lastContiguousSeq(conversationId, QStringLiteral("0"));
        if (!parseDecimalId(cursor))
            return;
        realtime.sendDelivered(conversationId, cursor);
        if (!markRead || !mainWindow.isConversationVisiblyActive()
            || conversationId != mainWindow.selectedConversationId())
            return;
        QString error;
        if (!localStore.markConversationRead(conversationId, cursor, &error))
            return;
        mainWindow.markConversationRead(conversationId, cursor);
        realtime.sendRead(conversationId, cursor);
    };

    QObject::connect(&loginWindow, &LoginWindow::loginRequested, &auth, &AuthController::login);
    QObject::connect(&loginWindow, &LoginWindow::registerRequested, &auth, &AuthController::registerAccount);
    QObject::connect(&auth, &AuthController::busyChanged, &loginWindow, &LoginWindow::setBusy);
    QObject::connect(&chat, &ChatController::realtimeStatusChanged, &mainWindow, &MainWindow::setRealtimeStatus);
    QObject::connect(&sync, &SyncManager::conversationsUpdated, &mainWindow,
                     [&](const QVector<ConversationSummary> &items) {
                         mainWindow.setConversations(items);
                         social.syncGroupAvatars(items);
                         for (const ConversationSummary &item : items) {
                             if (item.type == 2)
                                 avatars.requestGroup(item.id, item.groupAvatarKey);
                             else if (parseDecimalId(item.peerId))
                                 avatars.requestProfile(item.peerId, item.peerAvatarKey);
                         }
                     });
    QObject::connect(&avatars, &AvatarManager::groupReady, &conversations, &ConversationModel::updateGroupAvatar);
    QObject::connect(&avatars, &AvatarManager::ready, &mainWindow,
                     [&](const QString &userId, const QString &path) {
                         if (userId == session.tokens().user.id) {
                             mainWindow.setCurrentUserAvatar(path);
                             settingsDialog.setAvatar(path);
                         }
                         mainWindow.setMemberAvatar(userId, path);
                         contactsDialog.setUserAvatar(userId, path);
                         groupDialog.setUserAvatar(userId, path);
                         conversations.updateUserAvatar(userId, path);
                         messages.updateUserAvatar(userId, path);
                     });
    QObject::connect(&session, &SessionManager::sessionChanged, &avatars, [&]() {
        if (!session.isAuthenticated()) {
            settingsDialog.setAvatar({});
            avatars.clearAccount();
        }
    });
    QObject::connect(&sync, &SyncManager::stateChanged, &mainWindow, &MainWindow::setSyncStatus);
    QObject::connect(&realtime, &WsClient::ready, &sync, [&]() {
        social.refreshPendingCount();
        if (firstRealtimeReady) {
            firstRealtimeReady = false;
            return;
        }
        sync.syncAfterReconnect();
    });
    QObject::connect(&realtime, &WsClient::authenticationRequired, &auth, [&](const QString &) {
        mainWindow.setConnectionStatus(QStringLiteral("正在刷新登录会话"));
        auth.refreshSession();
    });
    QObject::connect(&auth, &AuthController::sessionRefreshed, &mainWindow, [&]() {
        mainWindow.setConnectionStatus(QStringLiteral("正在重新连接"));
        chat.connectRealtime();
    });
    QObject::connect(&auth, &AuthController::sessionExpired, &mainWindow, [&](const QString &message) {
        chat.disconnectRealtime();
        sync.stop();
        firstRealtimeReady = true;
        localStore.close();
        mainWindow.resetForAccountChange();
        contactsDialog.hide();
        groupDialog.hide();
        settingsDialog.hide();
        imagePreviewDialog.hide();
        mainWindow.hide();
        loginWindow.showMessage(QStringLiteral("登录已失效：%1").arg(message), true);
        loginWindow.show();
        auth.logout();
    });
    QObject::connect(&chat, &ChatController::messageReceived, &sync,
                     [&sync](const ChatMessage &message, bool) {
                         sync.detectSequenceGap(message.conversationId, message.seq);
                     });
    QObject::connect(&mainWindow, &MainWindow::messageSendRequested, &chat, &ChatController::sendText);
    QObject::connect(&mainWindow, &MainWindow::conversationSelected, &mainWindow, [&](const QString &conversationId) {
        messages.replace(localStore.listMessages(conversationId));
        prepareVisibleImages();
        requestMessageAvatars();
        QTimer::singleShot(0, &mainWindow, [&, conversationId]() {
            acknowledgeConversation(conversationId, true);
        });
    });
    QObject::connect(&chat, &ChatController::localMessageCreated, &mainWindow, [&](const ChatMessage &message) {
        if (message.conversationId == mainWindow.selectedConversationId())
            messages.upsert(message);
        avatars.request(message.senderId);
        mainWindow.handleLocalMessageCreated(message);
        sounds.playSent();
        const QString preview = messagePreview(message);
        mainWindow.updateConversationPreview(message.conversationId, preview, message.createdAt,
                                             0, message.seq);
        if (message.conversationId == mainWindow.selectedConversationId())
            prepareVisibleImages();
    });
    QObject::connect(&chat, &ChatController::messageReceived, &mainWindow, [&](const ChatMessage &message, bool inserted) {
        if (message.conversationId == mainWindow.selectedConversationId())
            messages.upsert(message);
        avatars.request(message.senderId);
        const QString preview = messagePreview(message);
        const bool readingCurrent = inserted && message.senderId != session.tokens().user.id
            && message.conversationId == mainWindow.selectedConversationId()
            && mainWindow.isConversationVisiblyActive();
        mainWindow.updateConversationPreview(message.conversationId, preview, message.createdAt,
                                             inserted && !readingCurrent
                                                 && message.senderId != session.tokens().user.id ? 1 : 0,
                                             message.seq);
        if (inserted)
            acknowledgeConversation(message.conversationId, readingCurrent);
        if (inserted && message.senderId != session.tokens().user.id)
            sounds.playReceived();
        if (message.conversationId == mainWindow.selectedConversationId())
            prepareVisibleImages();
    });
    QObject::connect(&chat, &ChatController::messageAccepted, &mainWindow,
                     [&](const QString &senderId, const QString &clientMsgId,
                         const QString &messageId, const QString &seq) {
                         messages.updateAccepted(senderId, clientMsgId, messageId, seq);
                     });
    QObject::connect(&chat, &ChatController::sendFailed, &mainWindow,
                     [&](const QString &senderId, const QString &clientMsgId,
                         const QString &message, bool retryable) {
                         messages.updateState(senderId, clientMsgId,
                                              retryable ? MessageState::Pending : MessageState::Failed);
                         mainWindow.setActionStatus(message);
                     });
    QObject::connect(&sync, &SyncManager::messagesStored, &mainWindow, [&](const QString &conversationId) {
        if (conversationId == mainWindow.selectedConversationId()) {
            messages.replace(localStore.listMessages(conversationId));
            prepareVisibleImages();
            requestMessageAvatars();
            if (mainWindow.isConversationVisiblyActive())
                acknowledgeConversation(conversationId, true);
        }
    });
    QObject::connect(&sync, &SyncManager::reconnectSyncCompleted, &chat, &ChatController::resendPending);
    QObject::connect(&mainWindow, &MainWindow::attachmentSendRequested, &chat, &ChatController::sendFile);
    QObject::connect(&chat, &ChatController::uploadStarting, &mainWindow, [&](const ChatMessage &message) {
        if (message.conversationId == mainWindow.selectedConversationId())
            messages.upsert(message);
        mainWindow.updateConversationPreview(message.conversationId, messagePreview(message),
                                             message.createdAt, 0);
    });
    QObject::connect(&chat, &ChatController::uploadProgress, &mainWindow,
                     [&](const QString &clientMsgId, int percent) {
                         messages.updateTransferProgress(session.tokens().user.id, clientMsgId,
                                                         percent, TransferDirection::Upload);
                     });
    QObject::connect(&chat, &ChatController::uploadFailed, &mainWindow,
                     [&](const QString &clientMsgId, const QString &message) {
                         if (!clientMsgId.isEmpty()) {
                             messages.updateTransferProgress(session.tokens().user.id, clientMsgId,
                                                             -1, TransferDirection::None);
                             messages.updateState(session.tokens().user.id, clientMsgId,
                                                  MessageState::Failed);
                         }
                         mainWindow.setActionStatus(QStringLiteral("附件上传失败：%1").arg(message));
                     });
    QObject::connect(&mainWindow, &MainWindow::transferCancelRequested, &chat,
                     [&](const QString &attachmentId, const QString &clientMsgId, bool upload) {
                         if (upload)
                             chat.cancelUpload(clientMsgId);
                         else
                             chat.cancelDownload(attachmentId);
                     });
    QObject::connect(&mainWindow, &MainWindow::localFileRequested, &mainWindow, [](const QString &path) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });
    QObject::connect(&mainWindow, &MainWindow::imagePreviewRequested, &imagePreviewDialog,
                     [&](const QString &thumbnailPath, const QString &title) {
                         if (imagePreviewDialog.load(thumbnailPath, title)) {
                             imagePreviewDialog.show();
                             imagePreviewDialog.raise();
                             imagePreviewDialog.activateWindow();
                         }
                     });
    QObject::connect(&mainWindow, &MainWindow::attachmentRequested, &mainWindow,
                     [&](const QString &attachmentId, const QString &suggestedName) {
                         const QString safeName = safeDownloadFileName(suggestedName, attachmentId);
                         const QString directory =
                             QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
                         const QString path = QFileDialog::getSaveFileName(
                             &mainWindow, QStringLiteral("保存附件"),
                             uniqueDownloadPath(directory, safeName));
                         if (!path.isEmpty())
                             chat.downloadAttachment(attachmentId, path);
                     });
    QObject::connect(&chat, &ChatController::downloadProgress, &mainWindow,
                     [&](const QString &attachmentId, qint64 received, qint64 total) {
                         const int percent = total > 0
                             ? static_cast<int>(qBound<qint64>(qint64(0), received * 100 / total, qint64(100)))
                             : 0;
                         messages.updateAttachmentTransfer(attachmentId, percent,
                                                           TransferDirection::Download);
                         mainWindow.setActionStatus(
                             total > 0 ? QStringLiteral("下载中 %1%").arg(received * 100 / total) : QStringLiteral("下载中"));
                     });
    QObject::connect(&chat, &ChatController::downloadFinished, &mainWindow,
                     [&](const QString &attachmentId, const QString &path) {
                         messages.updateAttachmentLocalPath(attachmentId, path);
                         messages.updateAttachmentTransfer(attachmentId, -1, TransferDirection::None);
                         thumbnails.request(attachmentId, path, chat.cachedThumbnailPath(attachmentId));
                         mainWindow.setActionStatus(QStringLiteral("文件已保存，可点击文件卡片打开"));
                     });
    QObject::connect(&chat, &ChatController::downloadFailed, &mainWindow,
                     [&](const QString &attachmentId, const QString &message) {
                         messages.updateAttachmentTransfer(attachmentId, -1, TransferDirection::None);
                         mainWindow.setActionStatus(QStringLiteral("下载失败：%1").arg(message));
                     });
    QObject::connect(&thumbnails, &ThumbnailManager::ready, &mainWindow,
                     [&](const QString &attachmentId, const QString &thumbnailPath) {
                         messages.updateAttachmentThumbnail(attachmentId, thumbnailPath);
                     });
    QObject::connect(&mainWindow, &MainWindow::retryRequested, &chat, &ChatController::retryMessage);
    QObject::connect(&mainWindow, &MainWindow::retryRequested, &mainWindow, [&](const ChatMessage &message) {
        messages.updateState(message.senderId, message.clientMsgId, MessageState::Pending);
    });
    QObject::connect(&chat, &ChatController::receiptChanged, &mainWindow,
                     [&](const QString &conversationId, const QString &readerId,
                         const QString &deliveredSeq, const QString &readSeq) {
                         if (conversations.typeOf(conversationId) != 1
                             || readerId == session.tokens().user.id)
                             return;
                         messages.updateReceipt(conversationId, session.tokens().user.id,
                                                deliveredSeq, readSeq);
                     });
    QObject::connect(&application, &QGuiApplication::applicationStateChanged, &mainWindow,
                     [&](Qt::ApplicationState state) {
                         if (state == Qt::ApplicationActive)
                             social.refreshPendingCount();
                         if (state == Qt::ApplicationActive && mainWindow.isConversationVisiblyActive())
                             acknowledgeConversation(mainWindow.selectedConversationId(), true);
                     });
    QObject::connect(&mainWindow, &MainWindow::contactsRequested, &contactsDialog, [&]() {
        mainWindow.showContactsWorkspace();
        contactsDialog.refresh();
    });
    QObject::connect(&mainWindow, &MainWindow::groupsRequested, &sync, &SyncManager::syncPeriodically);
    QObject::connect(&mainWindow, &MainWindow::createGroupRequested, &groupDialog, [&]() {
        groupDialog.openCreatePage();
        groupDialog.show();
        groupDialog.raise();
        groupDialog.activateWindow();
    });
    QObject::connect(&mainWindow, &MainWindow::memberListRequested, &social, &SocialController::loadGroupMembers);
    QObject::connect(&social, &SocialController::groupAvatarMembersLoaded, &conversations,
                     [&](const QString &groupId, const QVector<GroupMemberItem> &members) {
                         QStringList ids;
                         for (const auto &member : members) {
                             ids.append(member.userId);
                             avatars.requestProfile(member.userId, member.avatarKey);
                         }
                         conversations.setGroupAvatarMembers(groupId, ids);
                     });
    QObject::connect(&social, &SocialController::groupMembersLoaded, &mainWindow, &MainWindow::setGroupMembers);
    QObject::connect(&social, &SocialController::groupMembersLoaded, &avatars,
                     [&](const QString &, const QVector<GroupMemberItem> &members) {
                         for (const auto &member : members)
                             avatars.requestProfile(member.userId, member.avatarKey);
                     });
    const auto requestProfiles = [&](const QVector<UserProfile> &users) {
        for (const auto &user : users)
            avatars.requestProfile(user.id, user.avatarKey);
    };
    QObject::connect(&social, &SocialController::friendsLoaded, &avatars, requestProfiles);
    QObject::connect(&social, &SocialController::usersFound, &avatars, requestProfiles);
    QObject::connect(&social, &SocialController::requestsLoaded, &avatars,
                     [&](const QVector<FriendRequestItem> &requests) {
                         for (const auto &request : requests)
                             avatars.requestProfile(request.peer.id, request.peer.avatarKey);
                     });
    QObject::connect(&social, &SocialController::groupMembersFailed, &mainWindow, &MainWindow::groupMembersFailed);
    QObject::connect(&mainWindow, &MainWindow::groupMembersRequested, &groupDialog, [&](const QString &conversationId) {
        groupDialog.manageConversation(conversationId);
        groupDialog.show();
        groupDialog.raise();
        groupDialog.activateWindow();
    });
    QObject::connect(&mainWindow, &MainWindow::settingsRequested, &mainWindow, [&]() {
        settingsDialog.show();
        settingsDialog.raise();
        settingsDialog.activateWindow();
    });
    QObject::connect(&settingsDialog, &SettingsDialog::avatarUploadRequested, &mainWindow,
                     [&](const QString &localPath) {
                         if (!session.isAuthenticated())
                             return;
                         http.uploadFile(QStringLiteral("/api/v1/users/me/avatar"), localPath,
                             [](qint64, qint64) {},
                             [&, account = session.tokens().user.id](const QJsonObject &user) {
                                 if (account != session.tokens().user.id)
                                     return;
                                 mainWindow.setActionStatus(QStringLiteral("头像已更新"));
                                 avatars.requestProfile(session.tokens().user.id, user.value(QStringLiteral("avatar_key")).toString());
                             },
                             [&](int, const QString &message) {
                                 mainWindow.setActionStatus(QStringLiteral("头像上传失败：%1").arg(message));
                             });
                     });
    QObject::connect(&social, &SocialController::directConversationReady, &sync, [&](const ConversationSummary &) {
        sync.syncPeriodically();
    });
    QObject::connect(&social, &SocialController::directConversationReady, &mainWindow,
                     [&](const ConversationSummary &conversation) {
                         mainWindow.openDirectConversation(conversation);
                         avatars.requestProfile(conversation.peerId, conversation.peerAvatarKey);
                     });
    QObject::connect(&social, &SocialController::groupCreated, &mainWindow, &MainWindow::showCreatedGroup);
    QObject::connect(&social, &SocialController::groupCreated, &avatars, [&](const ConversationSummary &group) {
        avatars.requestGroup(group.id, group.groupAvatarKey);
    });
    QObject::connect(&social, &SocialController::operationSucceeded, &sync, [&](const QString &) {
        sync.syncPeriodically();
    });
    QObject::connect(&groupDialog, &GroupDialog::conversationChanged, &sync, [&](const QString &) {
        sync.syncPeriodically();
    });
    QObject::connect(&auth, &AuthController::errorOccurred, &loginWindow,
                     [&loginWindow](const QString &message) { loginWindow.showMessage(message, true); });
    QObject::connect(&auth, &AuthController::registerSucceeded, &loginWindow, &LoginWindow::registrationSucceeded);
    QObject::connect(&auth, &AuthController::loginSucceeded, &loginWindow, [&]() {
        QString storeError;
        if (!localStore.openForAccount(session.tokens().user.id, &storeError)) {
            loginWindow.showMessage(QStringLiteral("本地缓存初始化失败：%1").arg(storeError), true);
            auth.logout();
            return;
        }
        mainWindow.setCurrentUser(session.tokens().user);
        avatars.requestProfile(session.tokens().user.id, session.tokens().user.avatarKey);
        mainWindow.setConnectionStatus(QStringLiteral("正在连接"));
        mainWindow.show();
        loginWindow.hide();
        sync.startForCurrentAccount();
        sync.syncAfterLogin();
        chat.connectRealtime();
    });
    QObject::connect(&mainWindow, &MainWindow::logoutRequested, &mainWindow, [&]() {
        if (SettingsDialog::confirmLogout()
            && QMessageBox::question(&mainWindow, QStringLiteral("退出登录"),
                                     QStringLiteral("确定退出当前账号吗？本机缓存会保留，正在发送或传输的任务会停止。"),
                                     QMessageBox::Yes | QMessageBox::No,
                                     QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        auth.logout();
        chat.disconnectRealtime();
        sync.stop();
        firstRealtimeReady = true;
        localStore.close();
        mainWindow.resetForAccountChange();
        contactsDialog.hide();
        groupDialog.hide();
        settingsDialog.hide();
        imagePreviewDialog.hide();
        mainWindow.hide();
        loginWindow.show();
    });

    loginWindow.show();
    return application.exec();
}
