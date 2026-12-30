#include "character-growth-definition.h"

#include <QFile>
#include <QJsonDocument>
#include <QResource>

static QJsonObject loadNeutralCharacter()
{
    // Referencing the resource also links its object from the static engine library.
    Q_INIT_RESOURCE(character_growth);
    QFile definition(QStringLiteral(":/growth/neutral.json"));
    if (!definition.open(QIODevice::ReadOnly))
        return QJsonObject();
    return QJsonDocument::fromJson(definition.readAll()).object();
}

QJsonObject CharacterGrowthDefinition::neutral()
{
    static const QJsonObject definition = loadNeutralCharacter();
    return definition;
}
