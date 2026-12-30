template <class T>
class QList {
public:
    QList();
    ~QList();
    int length() const;
    void clear();
    void append(const T &elem);
    void prepend(const T &elem);
    bool isEmpty() const;
    bool contains(const T &value) const;
    T first() const;
    T last() const;
    void removeAt(int i);
    int removeAll(const T &value);
    bool removeOne(const T &value);
    QList<T> mid(int pos, int length = -1) const;
    int indexOf(const T &value, int from = 0);
    void replace(int i, const T &value);
    void swapItemsAt(int i, int j);
};

%extend QList {
    T at(int i) const
    {
        return $self->value(i);
    }
}

// Player wrappers for the same native seat compare equal even when Lua
// allocated two different userdata objects. The set borrows its keys and
// provides no traversal order. Keep ordered results in the original lists.
template <class T>
class QSet {
public:
    QSet();
    ~QSet();
    bool contains(T value) const;
    void insert(T value);
    void clear();
};

%template(PlayerSet) QSet<const Player *>;
%template(SPlayerList) QList<ServerPlayer *>;
%template(PlayerList)  QList<const Player *>;
%template(CardList) QList<const Card *>;
%template(IntList) QList<int>;
%template(BoolList) QList<bool>;
%template(SkillList) QList<const Skill *>;
%template(DelayedTrickList) QList<const DelayedTrick *>;
%template(CardsMoveList) QList<CardsMoveStruct>;
%template(PlaceList) QList<Player::Place>;
%template(PhaseList) QList<Player::Phase>;
%template(GeneralList) QList<const General *>;
%template(EquipCardList) QList<const EquipCard *>;
%template(SkillInstanceKeyList) QList<SkillInstanceKey>;
