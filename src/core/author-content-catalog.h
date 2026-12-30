#pragma once

#include <QByteArray>
#include <QStringList>
#include <QVariantList>
#include <QVector>

class AuthorContentCatalog
{
public:
    struct Entry {
        QString id;
        QString fileName;
        QString sourcePath;
        QString sha256;
        QString loadError;
        qint64 fileSize = 0;
        QString modifiedAtText;
        QStringList capabilities;
        QVariantList findings;
        QVariantList skills;
        QString riskLevel = QStringLiteral("low");
        bool blocked = false;
    };

    struct Result {
        QVector<Entry> entries;
        int builtinCount = 0;
        QString error;
    };

    static Result scan(const QString &assetRoot, const QString &userExtensionsRoot,
                       const QStringList &packageScripts);
    static Entry inspect(const QString &id, const QString &sourcePath);

private:
    static bool readSource(const QString &path, QByteArray *bytes, Entry *entry);
};
