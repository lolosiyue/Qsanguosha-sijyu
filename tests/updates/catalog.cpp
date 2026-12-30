// Standalone QtCore smoke test for the platform labels in release catalogs.
#include "update-catalog.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

static bool accepted(const QString &platform, const QString &name, qint64 size = 42,
                     const QString &host = "https://github.com")
{
    const QString base = host + "/lolosiyue/Qsanguosha-sijyu/releases/";
    QJsonObject asset{{"name", name}, {"size", size}, {"digest", "sha256:" + QString(64, 'a')},
                      {"browser_download_url", base + "download/20261231/" + name}};
    QJsonObject release{{"draft", false}, {"prerelease", false}, {"tag_name", "20261231"},
                        {"html_url", base + "tag/20261231"}, {"assets", QJsonArray{asset}}};
    auto catalog = QSanUpdates::releases(QJsonDocument(QJsonArray{release}).toJson(), "20251231", platform, false);
    return catalog.valid() && catalog.entries.size() == 1 && catalog.entries.first().downloadable;
}

int main()
{
    const QString arm = "QSanguosha-android-arm64-v8a.apk";
    const QString win = "QSanguosha-windows-x64.zip";
    if (!accepted("android-arm64", arm) || accepted("android-x86_64", arm)
        || !accepted("android-x86_64", "QSanguosha-android-x86_64.apk")
        || !accepted("android-arm64", "QSanguosha-android-universal.apk")
        || accepted("android-arm64", "QSanguosha.apk")
        || accepted("android-arm64", "QSanguosha-android-arm64-debug.apk")
        || !accepted("windows-x86_64", win) || accepted("linux-x86_64", win)
        || accepted("windows-x86_64", win, QSanUpdates::GameLimit + 1)
        || accepted("windows-x86_64", win, 1, "http://github.com")
        || accepted("windows-x86_64", win, 1, "https://example.invalid")) return 1;
    std::puts("PASS QtCore catalog labels, host, HTTPS and size");
}
