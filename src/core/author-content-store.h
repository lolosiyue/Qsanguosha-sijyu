#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <functional>

class AuthorContentStore
{
public:
    static constexpr int SchemaVersion = 1;
    static constexpr int PolicyVersion = 1;

    explicit AuthorContentStore(const QString &userDataRoot);

    QString root() const { return m_root; }
    QString extensionsRoot() const;
    bool ensureExtensionsRoot(QString *error) const;
    bool readConfirmations(QJsonObject *entries, QString *error) const;
    bool readFaults(QJsonObject *entries, QString *error) const;
    bool confirmAndEnable(const QString &id, const QString &sha256,
                          const QStringList &capabilities, QString *error) const;
    bool setEnabled(const QString &id, const QString &sha256, bool enabled, QString *error) const;
    bool revokeConfirmation(const QString &id, QString *error) const;
    bool recordFault(const QString &id, const QString &skillName, const QString &message,
                     const QString &traceback, QString *error) const;
    bool resetFaults(const QString &id, const QString &skillName, QString *error) const;
    bool writeLaunchSnapshot(const QString &sessionId, QJsonObject snapshot,
                             QString *path, QString *error) const;

    // Checks all existing components, including Windows reparse points.
    static bool safePath(const QString &path);

private:
    enum class Document { Confirmations, Faults };
    using Edit = std::function<bool(QJsonObject &, QString *)>;

    QString documentPath(Document document) const;
    bool read(Document document, QJsonObject *entries, int *revision, QString *error) const;
    bool update(Document document, const Edit &edit, QString *error) const;

    QString m_root;
};
