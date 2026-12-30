#include "author-content-catalog.h"
#include "author-content-store.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>

namespace {
constexpr qint64 MaxSourceBytes = 4 * 1024 * 1024;

enum class TokenKind { Symbol, Identifier, QuotedString, LongString };
struct Token {
    int start;
    int length;
    int line;
    TokenKind kind;
};

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r' || c == '\n';
}

bool isIdentifierStart(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

void consume(const QByteArray &source, int &position, int &line)
{
    if (source.at(position) == '\r'
        || (source.at(position) == '\n' && (position == 0 || source.at(position - 1) != '\r')))
        ++line;
    ++position;
}

int longDelimiter(const QByteArray &source, int position, char bracket)
{
    if (position >= source.size() || source.at(position) != bracket)
        return 0;
    int end = position + 1;
    while (end < source.size() && source.at(end) == '=')
        ++end;
    return end < source.size() && source.at(end) == bracket ? end - position + 1 : 0;
}

void consumeLong(const QByteArray &source, int delimiter, int &position, int &line)
{
    position += delimiter;
    while (position < source.size()) {
        if (longDelimiter(source, position, ']') == delimiter) {
            position += delimiter;
            return;
        }
        consume(source, position, line);
    }
}

class LuaTokens
{
public:
    explicit LuaTokens(const QByteArray &source) : m_source(source)
    {
        int position = 0;
        int line = 1;
        while (position < source.size()) {
            const char c = source.at(position);
            if (isSpace(c)) {
                consume(source, position, line);
                continue;
            }
            if (c == '-' && position + 1 < source.size() && source.at(position + 1) == '-') {
                position += 2;
                const int delimiter = longDelimiter(source, position, '[');
                if (delimiter)
                    consumeLong(source, delimiter, position, line);
                else
                    while (position < source.size() && source.at(position) != '\r' && source.at(position) != '\n')
                        ++position;
                continue;
            }

            Token token{position, 0, line, TokenKind::Symbol};
            const int delimiter = longDelimiter(source, position, '[');
            if (delimiter) {
                token.kind = TokenKind::LongString;
                consumeLong(source, delimiter, position, line);
            } else if (c == '"' || c == '\'') {
                token.kind = TokenKind::QuotedString;
                ++position;
                while (position < source.size()) {
                    const char next = source.at(position);
                    if (next == '\r' || next == '\n')
                        break;
                    ++position;
                    if (next == c)
                        break;
                    if (next != '\\' || position == source.size())
                        continue;
                    const char escape = source.at(position);
                    consume(source, position, line);
                    if (escape == '\r' && position < source.size() && source.at(position) == '\n')
                        ++position;
                    if (escape == 'z')
                        while (position < source.size() && isSpace(source.at(position)))
                            consume(source, position, line);
                }
            } else if (isIdentifierStart(c)) {
                token.kind = TokenKind::Identifier;
                do {
                    ++position;
                } while (position < source.size()
                         && (isIdentifierStart(source.at(position)) || isDigit(source.at(position))));
            } else {
                ++position;
            }
            token.length = position - token.start;
            m_tokens.append(token);
        }
    }

    int size() const { return m_tokens.size(); }
    int line(int i) const { return m_tokens.at(i).line; }
    bool hasKind(int i, TokenKind kind) const
    {
        return i >= 0 && i < size() && m_tokens.at(i).kind == kind;
    }
    bool isString(int i) const
    {
        return hasKind(i, TokenKind::QuotedString) || hasKind(i, TokenKind::LongString);
    }
    bool symbol(int i, char c) const
    {
        return hasKind(i, TokenKind::Symbol) && m_source.at(m_tokens.at(i).start) == c;
    }
    QByteArray identifier(int i) const
    {
        if (!hasKind(i, TokenKind::Identifier))
            return {};
        const Token &token = m_tokens.at(i);
        return QByteArray::fromRawData(m_source.constData() + token.start, token.length);
    }
    QByteArray string(int i) const
    {
        if (!isString(i))
            return {};
        const Token &token = m_tokens.at(i);
        const int end = token.start + token.length;
        if (token.kind == TokenKind::LongString) {
            const int delimiter = longDelimiter(m_source, token.start, '[');
            if (token.length < delimiter * 2 || longDelimiter(m_source, end - delimiter, ']') != delimiter)
                return {};
            QByteArray value = m_source.mid(token.start + delimiter, token.length - delimiter * 2);
            if (value.startsWith("\r\n") || value.startsWith("\n\r"))
                value.remove(0, 2);
            else if (value.startsWith('\r') || value.startsWith('\n'))
                value.remove(0, 1);
            return value;
        }
        if (token.length < 2 || m_source.at(end - 1) != m_source.at(token.start))
            return {};
        QByteArray value;
        for (int pos = token.start + 1; pos < end - 1; ++pos) {
            const char c = m_source.at(pos);
            if (c != '\\') {
                value.append(c);
                continue;
            }
            if (++pos == end - 1)
                return {};
            const char escape = m_source.at(pos);
            switch (escape) {
            case 'a': value.append('\a'); break;
            case 'b': value.append('\b'); break;
            case 'f': value.append('\f'); break;
            case 'n': value.append('\n'); break;
            case 'r': value.append('\r'); break;
            case 't': value.append('\t'); break;
            case 'v': value.append('\v'); break;
            case '\r':
                if (pos + 1 < end - 1 && m_source.at(pos + 1) == '\n')
                    ++pos;
                value.append('\n');
                break;
            case '\n': value.append('\n'); break;
            case 'z':
                while (pos + 1 < end - 1 && isSpace(m_source.at(pos + 1)))
                    ++pos;
                break;
            case 'x': {
                if (pos + 2 >= end - 1)
                    return {};
                bool ok;
                const uint byte = m_source.mid(pos + 1, 2).toUInt(&ok, 16);
                if (!ok)
                    return {};
                value.append(static_cast<char>(byte));
                pos += 2;
                break;
            }
            default:
                if (isDigit(escape)) {
                    int byte = escape - '0';
                    for (int count = 1; count < 3 && pos + 1 < end - 1 && isDigit(m_source.at(pos + 1)); ++count)
                        byte = byte * 10 + (m_source.at(++pos) - '0');
                    if (byte > 255)
                        return {};
                    value.append(static_cast<char>(byte));
                } else {
                    value.append(escape);
                }
                break;
            }
        }
        return value;
    }

private:
    const QByteArray &m_source;
    QVector<Token> m_tokens;
};

bool isSkillConstructor(const QByteArray &name)
{
    static const QList<QByteArray> prefixes{
        "CreateTriggerSkill", "CreateViewAsSkill", "CreateZeroCardViewAsSkill", "CreateOneCardViewAsSkill",
        "CreateFilterSkill", "CreateMaxCardsSkill", "CreateProhibitSkill", "CreateDistanceSkill",
        "CreateTargetModSkill", "CreateInvaliditySkill", "CreateAttackRangeSkill", "CreateDrawCardsSkill",
        "CreateMasochismSkill", "CreatePhaseChangeSkill", "CreateGameStartSkill", "CreateSkillCard",
        "CreateActiveSkill", "CreatePassiveSkill", "CreateVisibilitySkill", "CreateTransferSkill"
    };
    for (const QByteArray &prefix : prefixes)
        if (name.startsWith(prefix))
            return true;
    return false;
}

void addFinding(AuthorContentCatalog::Entry *entry, const char *capability, const char *severity,
                const QByteArray &symbol, int line)
{
    const QString key = QString::fromLatin1(capability);
    if (entry->capabilities.contains(key))
        return;
    entry->capabilities.append(key);
    const QString level = QString::fromLatin1(severity);
    const bool blocked = level == QLatin1String("danger");
    if (blocked) {
        entry->blocked = true;
        entry->riskLevel = QStringLiteral("high");
    } else if (level == QLatin1String("warning") && !entry->blocked) {
        entry->riskLevel = QStringLiteral("medium");
    }
    entry->findings.append(QVariantMap{
        {QStringLiteral("capability"), key}, {QStringLiteral("severity"), level},
        {QStringLiteral("symbol"), QString::fromUtf8(symbol)}, {QStringLiteral("line"), line},
        {QStringLiteral("blocked"), blocked}
    });
}

void scanLua(const QByteArray &source, AuthorContentCatalog::Entry *entry)
{
    static const QSet<QByteArray> osFunctions{"execute", "getenv", "remove", "rename",
        "tmpname", "setlocale", "exit"};
    static const QSet<QByteArray> nativeFunctions{"doScript", "getLuaState", "saveRecord", "setSocket",
        "deleteLater", "GetFileNames", "SetConfig", "Alert", "askForQml", "addQmlElement", "addQmlMark",
        "setUiFile", "setUiSlot", "doNotify", "doBroadcastNotify"};
    static const QSet<QByteArray> cardConstructors{"CreateBasicCard", "CreateTrickCard", "CreateDelayedTrick",
        "CreateDelayedTrickCard", "CreateEquipCard", "CreateWeapon", "CreateArmor", "CreateHorse",
        "CreateOffensiveHorse", "CreateDefensiveHorse", "CreateTreasure"};
    static const QSet<QByteArray> dynamicFunctions{"load", "loadstring", "loadfile", "dofile"};
    static const QSet<QByteArray> networkSymbols{"socket", "http", "https", "QUrl", "QTcpSocket",
        "QUdpSocket", "QWebSocket", "QNetworkAccessManager"};
    enum class Table { Skill, Translations };
    struct Scope { int depth; Table table; };
    QVector<Scope> scopes;
    QHash<int, Table> recognizedTables;
    QHash<QString, QString> translations;
    QStringList skillNames;
    QSet<QString> seenSkills;
    int depth = 0;
    const LuaTokens lua(source);
    for (int i = 0; i < lua.size(); ++i) {
        if (lua.symbol(i, '{')) {
            ++depth;
            const auto table = recognizedTables.constFind(i);
            if (table != recognizedTables.constEnd())
                scopes.append({depth, table.value()});
        }
        if (lua.symbol(i, '}')) {
            if (!scopes.isEmpty() && scopes.last().depth == depth)
                scopes.removeLast();
            --depth;
        }
        if (!scopes.isEmpty() && scopes.last().depth == depth) {
            if (scopes.last().table == Table::Skill) {
                int value = -1;
                if (lua.identifier(i) == "name" && lua.symbol(i + 1, '='))
                    value = i + 2;
                else if (lua.symbol(i, '[') && lua.string(i + 1) == "name"
                         && lua.symbol(i + 2, ']') && lua.symbol(i + 3, '='))
                    value = i + 4;
                if (value >= 0 && (lua.symbol(value + 1, ',') || lua.symbol(value + 1, ';')
                                   || lua.symbol(value + 1, '}'))) {
                    const QString name = QString::fromUtf8(lua.string(value));
                    if (!name.isEmpty() && !seenSkills.contains(name)) {
                        seenSkills.insert(name);
                        skillNames.append(name);
                    }
                }
            } else if (lua.symbol(i, '[') && lua.isString(i + 1)
                       && lua.symbol(i + 2, ']') && lua.symbol(i + 3, '=') && lua.isString(i + 4)
                       && (lua.symbol(i + 5, ',') || lua.symbol(i + 5, ';') || lua.symbol(i + 5, '}'))) {
                translations.insert(QString::fromUtf8(lua.string(i + 1)), QString::fromUtf8(lua.string(i + 4)));
            }
        }

        const QByteArray name = lua.identifier(i);
        if (name.isEmpty())
            continue;
        QByteArray member;
        if (lua.symbol(i + 1, '.') || lua.symbol(i + 1, ':'))
            member = lua.identifier(i + 2);
        else if (lua.symbol(i + 1, '[') && lua.symbol(i + 3, ']'))
            member = lua.string(i + 2);

        const auto finding = [&](const char *capability, const char *severity, const QByteArray &symbol) {
            addFinding(entry, capability, severity, symbol, lua.line(i));
        };
        const int argument = i + (lua.symbol(i + 1, '(') ? 2 : 1);
        const bool isCall = lua.symbol(i + 1, '(') || lua.symbol(argument, '{') || lua.isString(argument);
        if (isCall && isSkillConstructor(name)) {
            finding("skills", "info", name);
            if (lua.symbol(argument, '{'))
                recognizedTables.insert(argument, Table::Skill);
        }
        if (isCall && name == "LoadTranslationTable" && lua.symbol(argument, '{'))
            recognizedTables.insert(argument, Table::Translations);
        if (isCall && name == "General")
            finding("generals", "info", name);
        if (isCall && cardConstructors.contains(name))
            finding("cards", "info", name);
        if (name == "sgs" && member.startsWith("ai_"))
            finding("ai", "warning", name + '.' + member);
        if (name == "os" && osFunctions.contains(member))
            finding("os_exec", "danger", name + '.' + member);
        if (name == "io" && !member.isEmpty())
            finding("io_file", "danger", name + '.' + member);
        if (name == "debug" && !member.isEmpty())
            finding("debug_lib", "danger", name + '.' + member);
        if ((name == "package" && member == "loadlib") || dynamicFunctions.contains(name))
            finding("load_dynamic", "danger", member.isEmpty() ? name : name + '.' + member);
        if (isCall && name == "require") {
            finding("require_external", "warning", name);
            const QByteArray module = lua.string(argument);
            const QByteArray prefix = module.left(module.indexOf('.') < 0 ? module.size() : module.indexOf('.'));
            if (networkSymbols.contains(prefix))
                finding("network", "danger", module);
        }
        if (networkSymbols.contains(name) || networkSymbols.contains(member))
            finding("network", "danger", member.isEmpty() ? name : name + '.' + member);
        if (nativeFunctions.contains(name) || nativeFunctions.contains(member))
            finding("native_escape", "danger", member.isEmpty() ? name : name + '.' + member);
    }
    for (const QString &name : skillNames) {
        const QString displayName = translations.value(name);
        entry->skills.append(QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("displayName"), displayName.isEmpty() ? name : displayName}
        });
    }
}

bool extractConfigScripts(const QByteArray &source, QStringList *paths)
{
    const LuaTokens lua(source);
    for (int i = 0; i < lua.size(); ++i) {
        if (lua.identifier(i) != "extension_names" || !lua.symbol(i + 1, '=') || !lua.symbol(i + 2, '{'))
            continue;
        for (int item = i + 3; item < lua.size(); ++item) {
            if (lua.symbol(item, '}'))
                return true;
            if (!lua.isString(item))
                return false;
            const QString path = QString::fromUtf8(lua.string(item)).section(QLatin1Char(';'), 0, 0).trimmed();
            if (!path.startsWith(QLatin1String("extensions/"))
                || path.count(QLatin1Char('/')) != 1 || !path.endsWith(QLatin1String(".lua")))
                return false;
            paths->append(path);
            if (!lua.symbol(item + 1, '}')) {
                if (!lua.symbol(item + 1, ',') && !lua.symbol(item + 1, ';'))
                    return false;
                ++item;
            }
        }
        return false;
    }
    return false;
}

QString comparisonPath(const QString &path)
{
#ifdef Q_OS_WIN
    return path.toCaseFolded();
#else
    return path;
#endif
}
}

bool AuthorContentCatalog::readSource(const QString &path, QByteArray *bytes, Entry *entry)
{
    const QFileInfo info(path);
    if (!AuthorContentStore::safePath(path) || !info.isFile()) {
        entry->loadError = QStringLiteral("load_error");
        return false;
    }
    entry->fileSize = info.size();
    entry->modifiedAtText = info.lastModified().toLocalTime().toString(Qt::ISODate);
    if (entry->fileSize > MaxSourceBytes) {
        entry->loadError = QStringLiteral("file_too_large");
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        entry->loadError = QStringLiteral("load_error");
        return false;
    }
    *bytes = file.read(MaxSourceBytes + 1);
    if (bytes->size() > MaxSourceBytes) {
        entry->loadError = QStringLiteral("file_too_large");
        return false;
    }
    const QFileInfo after(path);
    if (file.error() != QFileDevice::NoError || !file.atEnd()
        || !AuthorContentStore::safePath(path) || !after.isFile()
        || after.size() != bytes->size() || after.lastModified() != info.lastModified()) {
        entry->loadError = QStringLiteral("load_error");
        return false;
    }
    entry->fileSize = bytes->size();
    return true;
}

AuthorContentCatalog::Entry AuthorContentCatalog::inspect(const QString &id, const QString &sourcePath)
{
    Entry entry;
    entry.id = id;
    entry.fileName = QFileInfo(sourcePath).fileName();
    entry.sourcePath = sourcePath;
    QByteArray source;
    if (readSource(sourcePath, &source, &entry)) {
        entry.sha256 = QString::fromLatin1(QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex());
        scanLua(source, &entry);
    }
    return entry;
}

AuthorContentCatalog::Result AuthorContentCatalog::scan(const QString &assetRoot, const QString &userExtensionsRoot,
                                                       const QStringList &packageScripts)
{
    Result result;
    QStringList scripts = packageScripts;
    const QDir assets(assetRoot);
    QByteArray config;
    Entry configFile;
    if (!readSource(assets.filePath(QStringLiteral("lua/config.lua")), &config, &configFile)
        || !extractConfigScripts(config, &scripts)) {
        result.error = QStringLiteral("invalid_extension_declaration");
        return result;
    }
    QSet<QString> declared;
    for (const QString &script : scripts) {
        const QString key = comparisonPath(script);
        if (declared.contains(key))
            continue;
        declared.insert(key);
        const QString path = assets.filePath(script);
        if (AuthorContentStore::safePath(path) && QFileInfo(path).isFile())
            ++result.builtinCount;
    }

    const auto collect = [&](const QString &root, const QString &prefix) {
        const QDir folder(root);
        if (!AuthorContentStore::safePath(root) || (folder.exists() && !folder.isReadable())) {
            result.error = QStringLiteral("unreadable_extensions_root: %1").arg(root);
            return;
        }
        const QFileInfoList files = folder.entryInfoList(QDir::Files | QDir::System | QDir::Hidden,
                                                        QDir::Name | QDir::IgnoreCase);
        for (const QFileInfo &file : files) {
            const QString name = file.fileName();
            if (!name.endsWith(QLatin1String(".lua"), Qt::CaseInsensitive))
                continue;
            const QString id = prefix + name;
            if (prefix == QLatin1String("extensions/") && declared.contains(comparisonPath(id)))
                continue;
            result.entries.append(inspect(id, file.absoluteFilePath()));
        }
    };
    collect(assets.filePath(QStringLiteral("extensions")), QStringLiteral("extensions/"));
    collect(userExtensionsRoot, QStringLiteral("user/"));
    return result;
}
