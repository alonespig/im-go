#include "ui/ImagePreviewDialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

ImagePreviewDialog::ImagePreviewDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("图片预览"));
    setObjectName(QStringLiteral("imagePreviewDialog"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("dialogSectionTitle"));
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_title);
    m_image = new QLabel(this);
    m_image->setAlignment(Qt::AlignCenter);
    m_image->setMinimumSize(320, 220);
    m_image->setObjectName(QStringLiteral("imagePreview"));
    layout->addWidget(m_image, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

bool ImagePreviewDialog::load(const QString &thumbnailPath, const QString &title)
{
    const QPixmap pixmap(thumbnailPath);
    if (pixmap.isNull())
        return false;
    m_title->setText(title.isEmpty() ? QStringLiteral("图片") : title);
    m_image->setMinimumSize(320, 220);
    m_image->setPixmap(pixmap.scaled(800, 560, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    adjustSize();
    return true;
}
