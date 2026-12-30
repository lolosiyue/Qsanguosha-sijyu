#include "author-session.h"
#include "character-growth-profile.h"
#include "character-growth-definition.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>

namespace {

QString profileError(const char *message)
{
    return QCoreApplication::translate("CharacterGrowthProfile", message);
}

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

bool isUuid(const QString &value)
{
    static const QRegularExpression pattern(QStringLiteral(
        "^[0-9a-f]{8}-[0-9a-f]{4}-[1-8][0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$"));
    return pattern.match(value).hasMatch();
}

QString profilePath()
{
    const QString overrideRoot = qEnvironmentVariable("QSAN_USER_DATA_ROOT");
    if (!overrideRoot.isEmpty())
        return QDir(overrideRoot).absoluteFilePath(QStringLiteral("character-growth.json"));
    // The GUI and a local dedicated server have different application names.
    const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return root.isEmpty() ? QString() : QDir(root).filePath(QStringLiteral("QSanguosha/character-growth.json"));
}

QJsonObject readDefinition()
{
    const QJsonObject definition = CharacterGrowthDefinition::neutral();
    if (definition.value(QStringLiteral("schemaVersion")).toInt() != 1
        || definition.value(QStringLiteral("id")).toString().isEmpty()
        || definition.value(QStringLiteral("version")).toString().isEmpty()
        || definition.value(QStringLiteral("routes")).toArray().isEmpty())
        return {};
    return definition;
}

struct Profile
{
    QString general;
    QString bindingId;
    QString definitionVersion;
    QJsonObject matches;
    QJsonObject selections;
};

const QStringList &evidenceFields()
{
    static const QStringList fields{QStringLiteral("slash_damage"), QStringLiteral("jink_success"),
                                    QStringLiteral("peach_rescue")};
    return fields;
}

QString evidenceField(const QJsonObject &route)
{
    const QJsonObject criterion = route.value(QStringLiteral("criterion")).toObject();
    const QString action = criterion.value(QStringLiteral("action")).toString();
    if (action == QLatin1String("slash_use"))
        return QStringLiteral("slash_damage");
    if (action == QLatin1String("jink_response"))
        return QStringLiteral("jink_success");
    if (action == QLatin1String("peach_use"))
        return QStringLiteral("peach_rescue");
    return {};
}

bool validEvidence(const QJsonObject &evidence)
{
    if (evidence.size() != evidenceFields().size())
        return false;
    for (const QString &field : evidenceFields()) {
        const QJsonValue value = evidence.value(field);
        if (!value.isDouble() || value.toInt(-1) < 0)
            return false;
    }
    return true;
}

bool readProfile(const QString &path, Profile *profile, QString *error)
{
    if (path.isEmpty())
        return fail(error, profileError("The character profile location is unavailable."));
    QFile file(path);
    if (!file.exists())
        return true;
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, profileError("The character profile could not be read."));

    const QJsonObject stored = QJsonDocument::fromJson(file.readAll()).object();
    const int schema = stored.value(QStringLiteral("schema_version")).toInt();
    const QJsonValue matches = stored.value(QStringLiteral("matches"));
    const QJsonValue selections = stored.value(QStringLiteral("selections"));
    Profile saved;
    saved.general = stored.value(QStringLiteral("general_id")).toString();
    saved.bindingId = stored.value(QStringLiteral("binding_id")).toString();
    saved.definitionVersion = stored.value(QStringLiteral("definition_version")).toString();
    const QString invalidProfile = profileError("The character profile has an unsupported or invalid format.");
    if ((schema != 1 && schema != 2)
        || saved.general.isEmpty() || !isUuid(saved.bindingId) || saved.definitionVersion.isEmpty()
        || !matches.isObject() || !selections.isObject())
        return fail(error, invalidProfile);
    saved.matches = matches.toObject();
    for (auto it = saved.matches.constBegin(); it != saved.matches.constEnd(); ++it) {
        if (!isUuid(it.key()) || !validEvidence(it.value().toObject()))
            return fail(error, invalidProfile);
    }
    const QJsonObject storedSelections = selections.toObject();
    for (auto it = storedSelections.constBegin(); it != storedSelections.constEnd(); ++it) {
        QJsonObject choice = it.value().toObject();
        if (schema == 1) {
            // v1 enforced the route and threshold, but did not retain the offer.
            choice = QJsonObject{
                {QStringLiteral("skill_id"), it.value().toString()},
                {QStringLiteral("origin"), QStringLiteral("legacy_v1")},
                {QStringLiteral("definition_version"), saved.definitionVersion}
            };
        }
        const QString origin = choice.value(QStringLiteral("origin")).toString();
        if (it.key().isEmpty() || choice.value(QStringLiteral("skill_id")).toString().isEmpty()
            || choice.value(QStringLiteral("definition_version")).toString() != saved.definitionVersion
            || (origin != QLatin1String("human") && origin != QLatin1String("legacy_v1"))
            || (origin == QLatin1String("human")
                && !choice.value(QStringLiteral("offered_skill_ids")).isArray()))
            return fail(error, invalidProfile);
        saved.selections.insert(it.key(), choice);
    }
    *profile = saved;
    return true;
}

bool saveProfile(const QString &path, const Profile &profile, QString *error)
{
    const QJsonObject stored{
        {QStringLiteral("schema_version"), 2},
        {QStringLiteral("general_id"), profile.general},
        {QStringLiteral("binding_id"), profile.bindingId},
        {QStringLiteral("definition_version"), profile.definitionVersion},
        {QStringLiteral("matches"), profile.matches},
        {QStringLiteral("selections"), profile.selections}
    };
    const QByteArray data = QJsonDocument(stored).toJson();
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly)
        || output.write(data) != data.size() || !output.commit())
        return fail(error, profileError("The character profile could not be saved."));
    return true;
}

bool matchesDefinition(const Profile &profile, const QJsonObject &definition)
{
    return !definition.isEmpty()
        && profile.general == definition.value(QStringLiteral("id")).toString()
        && profile.definitionVersion == definition.value(QStringLiteral("version")).toString();
}

int qualifyingMatches(const Profile &profile, const QJsonObject &route)
{
    const QString field = evidenceField(route);
    int count = 0;
    for (const QJsonValue &match : profile.matches) {
        if (match.toObject().value(field).toInt() > 0)
            ++count;
    }
    return count;
}

QVariantList candidates(const QJsonObject &definition, const QJsonObject &route, int count)
{
    const int threshold = route.value(QStringLiteral("matchThreshold")).toInt();
    if (threshold < 1 || count < threshold)
        return {};
    const QJsonArray skills = definition.value(QStringLiteral("skills")).toArray();
    QVariantList available;
    QSet<QString> included;
    for (const QJsonValue &entry : route.value(QStringLiteral("choices")).toArray()) {
        const QString id = entry.toObject().value(QStringLiteral("skillID")).toString();
        if (id.isEmpty() || included.contains(id))
            continue;
        for (const QJsonValue &skillValue : skills) {
            const QJsonObject skill = skillValue.toObject();
            if (skill.value(QStringLiteral("id")).toString() != id)
                continue;
            available.append(QVariantMap{
                {QStringLiteral("id"), id},
                {QStringLiteral("name"), skill.value(QStringLiteral("name")).toString()},
                {QStringLiteral("reason"), route.value(QStringLiteral("description")).toString()},
                {QStringLiteral("description"), skill.value(QStringLiteral("description")).toString()}
            });
            included.insert(id);
            break;
        }
    }
    return available.size() >= 2 ? available : QVariantList();
}

bool includesCandidate(const QVariantList &available, const QString &id)
{
    if (id.isEmpty())
        return false;
    for (const QVariant &candidate : available) {
        if (candidate.toMap().value(QStringLiteral("id")).toString() == id)
            return true;
    }
    return false;
}

QJsonArray offeredSkills(const QVariantList &candidates)
{
    QJsonArray ids;
    for (const QVariant &candidate : candidates)
        ids.append(candidate.toMap().value(QStringLiteral("id")).toString());
    return ids;
}

QString verifiedSelection(const QJsonObject &choice, const QVariantList &available)
{
    const QString selected = choice.value(QStringLiteral("skill_id")).toString();
    if (!includesCandidate(available, selected))
        return {};
    if (choice.value(QStringLiteral("origin")).toString() == QLatin1String("legacy_v1")
        || choice.value(QStringLiteral("offered_skill_ids")).toArray() == offeredSkills(available))
        return selected;
    return {};
}

QStringList verifiedSelections(const Profile &profile, const QJsonObject &definition)
{
    QStringList selected;
    for (const QJsonValue &entry : definition.value(QStringLiteral("routes")).toArray()) {
        const QJsonObject route = entry.toObject();
        const QJsonObject choice = profile.selections.value(route.value(QStringLiteral("id")).toString()).toObject();
        const QString saved = verifiedSelection(choice, candidates(definition, route, qualifyingMatches(profile, route)));
        if (!saved.isEmpty())
            selected.append(saved);
    }
    return selected;
}

bool lockProfile(const QString &path, QLockFile *lock, QString *error)
{
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath()))
        return fail(error, profileError("The character profile location is unavailable."));
    if (!lock->tryLock(1000))
        return fail(error, profileError("The character profile is busy or cannot be written."));
    return true;
}

} // namespace

QVariantMap CharacterGrowthProfile::status()
{
    if (AuthorSession::isActive())
        return {{QStringLiteral("growthIsolated"), true}};
    QString error;
    Profile profile;
    const QJsonObject definition = readDefinition();
    const bool loaded = readProfile(profilePath(), &profile, &error);
    const bool current = loaded && matchesDefinition(profile, definition);
    if (error.isEmpty() && definition.isEmpty())
        error = profileError("The character definition is unavailable.");
    if (error.isEmpty() && !profile.general.isEmpty() && !current)
        error = profileError("The character definition differs from the saved binding.");

    QVariantList directions;
    QStringList selectedSkills;
    for (const QJsonValue &entry : definition.value(QStringLiteral("routes")).toArray()) {
        const QJsonObject route = entry.toObject();
        const QString id = route.value(QStringLiteral("id")).toString();
        const int count = current ? qualifyingMatches(profile, route) : 0;
        const QVariantList available = candidates(definition, route, count);
        const QString selected = verifiedSelection(profile.selections.value(id).toObject(), available);
        if (!selected.isEmpty())
            selectedSkills.append(selected);
        directions.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), route.value(QStringLiteral("name")).toString()},
            {QStringLiteral("reason"), route.value(QStringLiteral("description")).toString()},
            {QStringLiteral("count"), count},
            {QStringLiteral("threshold"), route.value(QStringLiteral("matchThreshold")).toInt()},
            {QStringLiteral("candidates"), available},
            {QStringLiteral("selected"), selected}
        });
    }
    return {
        {QStringLiteral("availableGeneral"), definition.value(QStringLiteral("id")).toString()},
        {QStringLiteral("availableGeneralName"), definition.value(QStringLiteral("name")).toString()},
        {QStringLiteral("boundGeneral"), profile.general},
        {QStringLiteral("directions"), directions},
        {QStringLiteral("selected"), selectedSkills},
        {QStringLiteral("error"), error}
    };
}

QVariantMap CharacterGrowthProfile::binding()
{
    if (AuthorSession::isActive())
        return {};
    Profile profile;
    const QJsonObject definition = readDefinition();
    if (!readProfile(profilePath(), &profile, nullptr)
        || !matchesDefinition(profile, definition))
        return {};
    return {
        {QStringLiteral("general_id"), profile.general},
        {QStringLiteral("binding_id"), profile.bindingId},
        {QStringLiteral("skill_ids"), verifiedSelections(profile, definition)}
    };
}

bool CharacterGrowthProfile::bind(const QString &general, QString *error)
{
    if (AuthorSession::isActive())
        return fail(error, profileError("Character growth is disabled in author sessions."));
    if (error)
        error->clear();
    const QJsonObject definition = readDefinition();
    if (general.isEmpty() || general != definition.value(QStringLiteral("id")).toString())
        return fail(error, profileError("This character cannot be bound."));
    const QString path = profilePath();
    QLockFile lock(path + QStringLiteral(".lock"));
    Profile profile;
    if (!lockProfile(path, &lock, error) || !readProfile(path, &profile, error))
        return false;
    if (matchesDefinition(profile, definition))
        return true;
    if (profile.general == general)
        return fail(error, profileError("The character definition differs from the saved binding."));

    Profile binding;
    binding.general = general;
    binding.bindingId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    binding.definitionVersion = definition.value(QStringLiteral("version")).toString();
    return saveProfile(path, binding, error);
}

bool CharacterGrowthProfile::select(const QString &candidate, QString *error)
{
    if (AuthorSession::isActive())
        return fail(error, profileError("Character growth is disabled in author sessions."));
    if (error)
        error->clear();
    const QString path = profilePath();
    QLockFile lock(path + QStringLiteral(".lock"));
    Profile profile;
    if (!lockProfile(path, &lock, error) || !readProfile(path, &profile, error))
        return false;
    const QJsonObject definition = readDefinition();
    if (!matchesDefinition(profile, definition))
        return fail(error, profileError("Bind the character before choosing a skill."));
    for (const QJsonValue &entry : definition.value(QStringLiteral("routes")).toArray()) {
        const QJsonObject route = entry.toObject();
        const QVariantList available = candidates(definition, route, qualifyingMatches(profile, route));
        if (!includesCandidate(available, candidate))
            continue;
        const QString id = route.value(QStringLiteral("id")).toString();
        const QJsonObject priorChoice = profile.selections.value(id).toObject();
        const QString prior = priorChoice.value(QStringLiteral("skill_id")).toString();
        if (prior == candidate) {
            if (verifiedSelection(priorChoice, available) == candidate)
                return true;
            return fail(error, profileError("The saved selection differs from the offered skills."));
        }
        if (!prior.isEmpty())
            return fail(error, profileError("A skill has already been chosen for this direction."));
        profile.selections.insert(id, QJsonObject{
            {QStringLiteral("skill_id"), candidate},
            {QStringLiteral("origin"), QStringLiteral("human")},
            {QStringLiteral("definition_version"), profile.definitionVersion},
            {QStringLiteral("offered_skill_ids"), offeredSkills(available)}
        });
        return saveProfile(path, profile, error);
    }
    return fail(error, profileError("This skill is not an unlocked candidate."));
}

QStringList CharacterGrowthProfile::selectedSkills(const QString &general)
{
    if (AuthorSession::isActive())
        return {};
    const QVariantMap state = status();
    if (general.isEmpty() || state.value(QStringLiteral("boundGeneral")).toString() != general)
        return {};
    return state.value(QStringLiteral("selected")).toStringList();
}

bool CharacterGrowthProfile::recordMatch(const QVariantMap &summary, const QVariantMap &sessionBinding,
                                         const QString &seat, const QString &general,
                                         QStringList *creditedDirections, QString *error)
{
    if (error)
        error->clear();
    if (creditedDirections)
        creditedDirections->clear();
    if (AuthorSession::isActive())
        return false;
    const QString matchId = summary.value(QStringLiteral("match_id")).toString();
    const QString bindingId = summary.value(QStringLiteral("binding_id")).toString();
    const QVariant schema = summary.value(QStringLiteral("schema_version"));
    if (seat.isEmpty() || general.isEmpty() || sessionBinding.isEmpty()
        || summary.value(QStringLiteral("seat")).toString() != seat
        || summary.value(QStringLiteral("general_id")).toString() != general
        || sessionBinding.value(QStringLiteral("general_id")).toString() != general
        || sessionBinding.value(QStringLiteral("binding_id")).toString() != bindingId
        || QJsonValue::fromVariant(schema).toInt() != 1 || !isUuid(matchId) || !isUuid(bindingId))
        return false;

    QJsonObject evidence;
    for (const QString &field : evidenceFields())
        evidence.insert(field, QJsonValue::fromVariant(summary.value(field)));
    if (!validEvidence(evidence))
        return false;

    const QString path = profilePath();
    QLockFile lock(path + QStringLiteral(".lock"));
    Profile profile;
    if (!lockProfile(path, &lock, error) || !readProfile(path, &profile, error))
        return false;
    const QJsonObject definition = readDefinition();
    if (profile.bindingId != bindingId || profile.general != general
        || !matchesDefinition(profile, definition))
        return false;
    const QJsonValue prior = profile.matches.value(matchId);
    if (prior.isObject()) {
        if (prior.toObject() == evidence)
            return true;
        return fail(error, profileError("Conflicting character growth evidence was received for this match."));
    }
    profile.matches.insert(matchId, evidence);
    if (!saveProfile(path, profile, error))
        return false;
    if (creditedDirections) {
        for (const QJsonValue &entry : definition.value(QStringLiteral("routes")).toArray()) {
            const QJsonObject route = entry.toObject();
            if (evidence.value(evidenceField(route)).toInt() > 0)
                creditedDirections->append(route.value(QStringLiteral("id")).toString());
        }
    }
    return true;
}
