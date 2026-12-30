#ifndef QSAN_PHYSICAL_DECK_H
#define QSAN_PHYSICAL_DECK_H

#include <QStringList>

class Engine;

namespace QSanCards {

// Each extra set is one copy of every native standard and maneuvering card.
inline int extraIdentityDeckSets(const QString &mode)
{
    if (mode == QStringLiteral("100p")) return 5;
    if (mode == QStringLiteral("1000p")) return 50;
    return 0;
}

// Return the configured physical deck in registry order without consuming RNG.
QList<int> eligiblePhysicalCards(const Engine &engine, const QString &mode, bool hegemony,
    const QStringList &bannedPackages, bool derivative = false);

}

#endif
