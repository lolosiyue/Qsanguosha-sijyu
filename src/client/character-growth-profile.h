#ifndef CHARACTER_GROWTH_PROFILE_H
#define CHARACTER_GROWTH_PROFILE_H

#include <QStringList>
#include <QVariantMap>

class CharacterGrowthProfile
{
public:
    static QVariantMap status();
    static QVariantMap binding();
    static bool bind(const QString &general, QString *error = nullptr);
    static bool select(const QString &candidate, QString *error = nullptr);
    static QStringList selectedSkills(const QString &general);

    static bool recordMatch(const QVariantMap &summary, const QVariantMap &sessionBinding,
                            const QString &seat, const QString &general,
                            QStringList *creditedDirections, QString *error = nullptr);
};

#endif
