#pragma once

#include <QDialog>

class QLabel;

class ImagePreviewDialog final : public QDialog {
public:
    explicit ImagePreviewDialog(QWidget *parent = nullptr);
    bool load(const QString &thumbnailPath, const QString &title);

private:
    QLabel *m_image = nullptr;
    QLabel *m_title = nullptr;
};
