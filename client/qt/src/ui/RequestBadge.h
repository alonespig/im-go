#pragma once

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

class RequestBadge final : public QLabel {
public:
    RequestBadge(QPushButton *button, Qt::Alignment vertical, bool messages = false)
        : QLabel(button)
    {
        setObjectName(messages ? "messageBadge" : "requestBadge");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAlignment(Qt::AlignCenter);
        auto *layout = new QHBoxLayout(button);
        layout->setContentsMargins(0, 0, vertical == Qt::AlignTop ? 0 : 12, 0);
        layout->addWidget(this, 0, Qt::AlignRight | vertical);
        hide();
    }

    void setCount(quint64 count)
    {
        setText(count > 99 ? QStringLiteral("99+") : QString::number(count));
        setAccessibleName((objectName() == "messageBadge" ? QStringLiteral("%1 条未读消息")
                                                          : QStringLiteral("%1 条待处理好友申请")).arg(count));
        setFixedSize(qMax(18, fontMetrics().horizontalAdvance(text()) + 8), 18);
        setVisible(count > 0);
    }
};
