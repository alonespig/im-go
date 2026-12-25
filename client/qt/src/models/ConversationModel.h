#pragma once

#include "protocol/Types.h"

#include <QAbstractListModel>
#include <QVector>

class ConversationModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        ConversationIdRole = Qt::UserRole + 1,
        PeerNameRole,
        PreviewRole,
        UnreadRole,
        LastTimeRole,
    };

    explicit ConversationModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    void replace(const QVector<ConversationSummary> &conversations);
    void clear();

private:
    QVector<ConversationSummary> m_conversations;
};
