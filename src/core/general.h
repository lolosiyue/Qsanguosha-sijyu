#ifndef _GENERAL_H
#define _GENERAL_H
#include <QSet>

class Skill;
class TriggerSkill;
class Package;

class General : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString kingdom READ getKingdom CONSTANT)
    Q_PROPERTY(int maxhp READ getMaxHp CONSTANT)
    Q_PROPERTY(bool male READ isMale STORED false CONSTANT)
    Q_PROPERTY(bool female READ isFemale STORED false CONSTANT)
    Q_PROPERTY(Gender gender READ getGender CONSTANT)
    Q_PROPERTY(bool lord READ isLord CONSTANT)
    Q_PROPERTY(bool hidden READ isHidden CONSTANT)

public:
    explicit General(Package *package, const QString &name, const QString &kingdom,
        int max_hp = 4, bool male = true, bool hidden = false, bool never_shown = false, int start_hp = pow(2, 31) - 1, int start_hujia = 0);

    // property getters/setters
    int getMaxHp() const;
    // Donor hegemony counts each general's contribution in half-HP units.
    int getDoubleMaxHp() const;
    int getMaxHpHead() const;
    int getMaxHpDeputy() const;
    void setHeadMaxHpAdjustedValue(int adjusted_value = -1);
    void setDeputyMaxHpAdjustedValue(int adjusted_value = -1);
    QString getKingdom() const;
    QString getKingdoms() const;
    QString getSubordinateKingdom() const;
    void setSubordinateKingdom(const QString &kingdom);
    bool isDoubleKingdoms() const;
    QStringList compareKingdomsWith(const General *other) const;
    bool isHegemonySelectable() const;
    bool canPairForHegemony(const General *deputy) const;
    bool isMale() const;
    bool isFemale() const;
    bool isNeuter() const;
    bool isSexless() const;
    bool isLord() const;
    bool isHidden() const;
    bool isTotallyHidden() const;
    void setStartHp(int hp);
    int getStartHp() const;
    void setStartHujia(int hujia);
    int getStartHujia() const;

    enum Gender
    {
        Sexless, Male, Female, Neuter
    };
    Q_ENUM(Gender)
    Gender getGender() const;
    void setGender(Gender gender);

    void addSkill(Skill *skill);
    void addSkill(const QString &skill_name);
    bool hasSkill(const QString &skill_name, bool related = false) const;
    bool hasHideSkill() const;
    QList<const Skill *> getSkillList() const;
    QList<const Skill *> getVisibleSkillList() const;
    QSet<const Skill *> getVisibleSkills() const;
    QSet<const TriggerSkill *> getTriggerSkills() const;

    void addRelateSkill(const QString &skill_name);
    QStringList getRelatedSkillNames() const;

    QString getPackage() const;
    QString getSkillDescription(bool include_name = false) const;
    QString getOracleText() const;
    QString getBriefName() const;

    inline QSet<QString> getExtraSkillSet() const
    {
        return extra_set;
    }

    QString getSubPackage() const;

    void setAudioType(const QString &filename, const QString &types);

    void setImage(const QString &general_name);
    QString getImage() const;

    bool hasPreSelectionSkill() const;
    QStringList getPreSelectionSkills() const;
    void addPreSelectionSkill(const QString &skill_name);

    void tryLoadingSkinTranslation(int skin_index) const;

    void addCompanion(const QString &name);
    bool isCompanionWith(const QString &name) const;
    QStringList getCompanionNames() const;
    QString getCompanions() const;

public slots:
    void lastWord() const;

private:
    bool rememberSkillName(const QString &skillName);

    QString kingdom;
    QString subordinate_kingdom;
    int max_hp;
    int head_max_hp_adjusted_value = 0;
    int deputy_max_hp_adjusted_value = 0;
    Gender gender;
    bool lord;
    QSet<QString> extra_set;
    QSet<QString> m_skillNames;
    QStringList skillname_list, related_skills, preselection_skills;
    bool hidden;
    bool never_shown;
    int start_hp;
    int start_hujia;
    QString sub_package;
    QString image;
    QStringList companions;
    mutable QSet<int> translated_skins;
};

#endif
