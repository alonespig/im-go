#pragma once

#include "protocol/Types.h"

#include <QSplitter>

class ConversationModel;
class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QPushButton;
class QSortFilterProxyModel;
class QStackedWidget;

class GroupDirectory final : public QSplitter {
    Q_OBJECT

public:
    explicit GroupDirectory(ConversationModel *model, QWidget *parent = nullptr);
    void selectGroup(const QString &id);
    void setMembers(const QString &id, const QVector<GroupMemberItem> &members);
    void setMemberAvatar(const QString &id, const QString &path);
    void membersFailed(const QString &id);
    void reset();

signals:
    void createRequested();
    void chatRequested(const QString &id);
    void manageRequested(const QString &id);
    void membersRequested(const QString &id);

protected:
    void showEvent(QShowEvent *event) override;

private:
    QWidget *createDirectory();
    QWidget *createProfile();
    void refreshSelection();
    void updateProfile();
    void requestMembers();

    QSortFilterProxyModel *m_groups;
    QLineEdit *m_search;
    QLabel *m_count;
    QListView *m_list;
    QStackedWidget *m_details;
    QLabel *m_empty;
    QLabel *m_photo;
    QLabel *m_name;
    QLabel *m_number;
    QLabel *m_memberTitle;
    QListWidget *m_members;
    QPushButton *m_retry;
    QString m_selected;
};
