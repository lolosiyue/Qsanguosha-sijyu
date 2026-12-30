#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

class AuthorSession
{
public:
    struct Entry {
        QString id;
        QByteArray source;
        QJsonObject faults;
    };

    static bool initializeFromLaunchFile(const QString &path, QString *error);
    static bool isActive();
    static const QVector<Entry> &entries();
    static const QString &userDataRoot();
    static const QString &signupIdentity();

private:
    QVector<Entry> m_entries;
    QString m_userDataRoot;
    QString m_signupIdentity;
};
