#pragma once

#include <QSqlDatabase>
#include <QString>

class LocalStore final {
public:
    LocalStore() = default;
    ~LocalStore();

    LocalStore(const LocalStore &) = delete;
    LocalStore &operator=(const LocalStore &) = delete;

    bool openForAccount(const QString &userId, QString *error = nullptr);
    void close();
    bool isOpen() const;
    QString databasePath() const;

private:
    bool applyMigrations(QString *error);

    QString m_connectionName;
    QString m_databasePath;
};
