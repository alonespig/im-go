#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;

class SettingsDialog final : public QDialog {
public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    static bool sendWithCtrlEnter();
    static bool confirmLogout();

private:
    void save();

    QComboBox *m_sendMode = nullptr;
    QCheckBox *m_confirmLogout = nullptr;
};
