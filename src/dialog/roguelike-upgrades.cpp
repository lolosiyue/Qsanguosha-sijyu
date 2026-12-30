#include "roguelike-upgrades.h"

#include "card.h"
#include "engine.h"
#include "expedition-skill-profile.h"
#include "game-rng.h"
#include "general.h"
#include "physical-deck.h"
#include "skill.h"

#include <QCoreApplication>
#include <QSet>
#include <limits>

namespace QSanExpedition {
namespace {

const QString BloodForSteelId = QStringLiteral("blood-for-steel");
const QString ArmoryId = QStringLiteral("vanguard-armory");
const QString EliteSpoilsId = QStringLiteral("elite-spoils");
const QString YieldInitiativeId = QStringLiteral("yield-initiative");
const QString LastStandId = QStringLiteral("last-stand-armor");
const QString FieldDressingId = QStringLiteral("field-dressing");
const QString SupplyRaidId = QStringLiteral("supply-raid");
const QString SiegeStoresId = QStringLiteral("siege-stores");
const QString FieldTriageId = QStringLiteral("field-triage");

QString translated(const char *source)
{
    return QCoreApplication::translate("RoguelikeRun", source);
}

bool has(const General *hero, const QStringList &chosen, const QString &id)
{
    return chosen.contains(id) || (hero && hero->hasSkill(id, true));
}

struct DimensionText {
    const char *id;
    const char *label;
};

DimensionText dimensionText(Dimension dimension)
{
    switch (dimension) {
    case Dimension::CardConversion: return { "card-conversion", QT_TRANSLATE_NOOP("RoguelikeRun", "Card conversion") };
    case Dimension::SlashTempo: return { "slash-tempo", QT_TRANSLATE_NOOP("RoguelikeRun", "Attack tempo") };
    case Dimension::SlashControl: return { "slash-control", QT_TRANSLATE_NOOP("RoguelikeRun", "Blocking Jink") };
    case Dimension::HandPressure: return { "hand-pressure", QT_TRANSLATE_NOOP("RoguelikeRun", "Hand pressure") };
    case Dimension::Judgment: return { "judgment", QT_TRANSLATE_NOOP("RoguelikeRun", "Deck and judgments") };
    case Dimension::CardFlow: return { "card-flow", QT_TRANSLATE_NOOP("RoguelikeRun", "Draw and exchange") };
    case Dimension::OpeningHand: return { "opening-hand", QT_TRANSLATE_NOOP("RoguelikeRun", "Opening hand") };
    case Dimension::Vitality: return { "vitality", QT_TRANSLATE_NOOP("RoguelikeRun", "Health and recovery") };
    case Dimension::Armor: return { "armor", QT_TRANSLATE_NOOP("RoguelikeRun", "Armor") };
    case Dimension::Equipment: return { "equipment", QT_TRANSLATE_NOOP("RoguelikeRun", "Equipment") };
    case Dimension::TurnOrder: return { "turn-order", QT_TRANSLATE_NOOP("RoguelikeRun", "Turn order") };
    case Dimension::Retaliation: return { "counterplay", QT_TRANSLATE_NOOP("RoguelikeRun", "Defense and retaliation") };
    case Dimension::Pindian: return { "pindian", QT_TRANSLATE_NOOP("RoguelikeRun", "Point duels") };
    case Dimension::PhaseTrade: return { "phase-exchange", QT_TRANSLATE_NOOP("RoguelikeRun", "Phase exchange") };
    case Dimension::DelayedTrick: return { "delayed-trick", QT_TRANSLATE_NOOP("RoguelikeRun", "Delayed tricks") };
    case Dimension::AfterBattle: return { "after-battle", QT_TRANSLATE_NOOP("RoguelikeRun", "After battle") };
    case Dimension::SlashUse: return { "slash-use", QT_TRANSLATE_NOOP("RoguelikeRun", "After using Slash") };
    case Dimension::SlashDamage: return { "slash-damage", QT_TRANSLATE_NOOP("RoguelikeRun", "Slash damage") };
    case Dimension::TrickUse: return { "trick-use", QT_TRANSLATE_NOOP("RoguelikeRun", "After using tricks") };
    case Dimension::DrawPhase: return { "draw-phase", QT_TRANSLATE_NOOP("RoguelikeRun", "Draw phase") };
    case Dimension::EquipLoss: return { "equip-loss", QT_TRANSLATE_NOOP("RoguelikeRun", "Losing equipment") };
    case Dimension::EquipEntry: return { "equip-entry", QT_TRANSLATE_NOOP("RoguelikeRun", "Gaining equipment") };
    case Dimension::JinkUse: return { "jink-use", QT_TRANSLATE_NOOP("RoguelikeRun", "Using or playing Jink") };
    case Dimension::FinishPhase: return { "finish-phase", QT_TRANSLATE_NOOP("RoguelikeRun", "Finish phase") };
    case Dimension::SkillMagnitude: return { "skill-magnitude", QT_TRANSLATE_NOOP("RoguelikeRun", "Skill amount") };
    case Dimension::SkillEcho: return { "skill-echo", QT_TRANSLATE_NOOP("RoguelikeRun", "Repeated resolution") };
    case Dimension::SkillSalvage: return { "skill-salvage", QT_TRANSLATE_NOOP("RoguelikeRun", "Recovering materials") };
    }
    Q_UNREACHABLE();
}

QString cardName(int id)
{
    const Card *card = Sanguosha->getEngineCard(id);
    return card ? card->objectName() : QString();
}

QList<int> availableCopies(const QList<int> &pool, const QString &name, const QSet<int> &used)
{
    QList<int> copies;
    for (int id : pool)
        if (!used.contains(id) && cardName(id) == name)
            copies << id;
    return copies;
}

} // namespace

const QList<Upgrade> &upgrades()
{
    // The first twelve entries keep the version 2 ordering, including for
    // reward sets that a version 2 save has not reached yet.
    static const QList<Upgrade> catalog {
        { "wusheng", Family::Assault, Effect::Skill, 2, Dimension::CardConversion, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Turn red cards into Slash."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use several red cards as Slash with Paoxiao, or keep some for off-turn rescue with Jijiu."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Turn a spare red equipment card into Slash when you have no immediate use for the gear.") },
        { "paoxiao", Family::Assault, Effect::Skill, 2, Dimension::SlashTempo, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use Slash repeatedly."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Extra Slash uses need cards. Wusheng turns red cards into more Slashes."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Keep more than one Slash so you can attack again after the opponent spends a Jink.") },
        { "qixi", Family::Assault, Effect::Skill, 2, Dimension::HandPressure, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use black cards as Dismantlement."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Spend a black card to strip the opponent's last hand card before a Guding Blade strike. You give up the black card's original use."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Spend a spare black card to remove armor before attacking.") },
        { "tieji", Family::Assault, Effect::Skill, 2, Dimension::SlashControl, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "A Slash can suppress non-compulsory skills and restrict Jink."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Guicai can spend a hand card to change the judgment to a suit the opponent may be unable to discard."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use it against an opponent with few cards, when matching the judged suit is harder.") },
        { "yingzi", Family::Strategy, Effect::Skill, 2, Dimension::CardFlow, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw one extra card in your draw phase. Your hand limit equals your maximum HP."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Fortitude raises the hand limit that Yingzi sets. Skipping your draw phase forfeits the extra draw."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "When wounded, keep extra defensive cards through discard because the hand limit still uses maximum HP."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw 1 extra card in your draw phase and set your hand limit to your maximum HP.") },
        { "guanxing", Family::Strategy, Effect::Skill, 2, Dimension::Judgment, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Inspect and arrange the deck in your preparation phase."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "In a duel you arrange two cards. Set them up for Luoyi's reveal or for your regular draw."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If you have a pending judgment, order the top cards to help the judgment and your next draw.") },
        { "jizhi", Family::Strategy, Effect::Skill, 2, Dimension::CardFlow, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use a trick to reveal the top card and improve your hand."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Jizhi needs a usable trick. Elite spoils can put Dismantlement in your opening hand."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If you reveal a Peach while wounded, exchange a spare hand card for it."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "When you use a trick, you may reveal and take the top card if it is non-basic, or discard or exchange it if it is basic.") },
        { "opening-draw", Family::Strategy, Effect::Draw, 2, Dimension::OpeningHand, QT_TRANSLATE_NOOP("RoguelikeRun", "Provisions"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw 1 additional starting card in every remaining battle."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "A larger opening hand gives Zhiheng more cards to exchange, but takes longer to empty for Kongcheng."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "An extra opening card gives you one more chance to find equipment or a useful trick before the opponent acts.") },
        { "max-hp", Family::Guard, Effect::Health, 2, Dimension::Vitality, QT_TRANSLATE_NOOP("RoguelikeRun", "Fortitude"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Gain 1 maximum HP and recover 1 HP."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "More HP helps you survive, but can raise Liegong's threshold or take you out of Last Stand Armor range."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Take it when wounded to carry the recovered HP into the next battle and raise the ceiling for future Peaches.") },
        { "opening-armor", Family::Guard, Effect::Armor, 2, Dimension::Armor, QT_TRANSLATE_NOOP("RoguelikeRun", "Armor Drill"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Start every remaining battle with 1 additional armor."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Armor helps when you yield the first turn. There is no refill during the same battle."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "The opening armor can absorb the first point of incoming damage while you build your hand.") },
        { "qingguo", Family::Guard, Effect::Skill, 2, Dimension::CardConversion, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use black hand cards as Jink."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If you take Qixi too, each black hand card must be spent on one purpose: Dismantlement or Jink."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Keep a black hand card you cannot play profitably as protection against the next Slash.") },
        { "kongcheng", Family::Guard, Effect::Skill, 2, Dimension::Retaliation, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "With an empty hand, avoid Slash and Duel as a target."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "The protection lasts only while your hand is empty. Decline Biyue or Lianying if you need to keep it."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Play your last useful card before ending the turn if you expect the opponent to attack with Slash or Duel.") },
        { "luoyi", Family::Assault, Effect::Skill, 3, Dimension::SlashTempo, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Skip the draw phase to reveal cards and strengthen Slash and Duel."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Guanxing can improve what you reveal. Skipping the draw phase means giving up Yingzi's extra card."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Choose the reveal when you can pressure the opponent with Slash or Duel and can afford to give up ordinary draws.") },
        { "liegong", Family::Assault, Effect::Skill, 3, Dimension::SlashControl, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Under its hand-count conditions, your Slash cannot be dodged by Jink."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "A lower opening HP makes the hand-count condition easier. Blood for Steel trades health for that and a Slash."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If the opponent starts with a large hand, check their card count before you discard any of it.") },
        { "zhiheng", Family::Strategy, Effect::Skill, 3, Dimension::CardFlow, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Discard cards to draw the same number."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Trade known equipment or defense cards for unknown draws. Emptying your hand can also trigger Lianying."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Exchange redundant equipment and keep the Jink you know you will need.") },
        { "biyue", Family::Strategy, Effect::Skill, 3, Dimension::CardFlow, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw one card at the end of your turn."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "A fresh card may help you defend, but taking it turns off Kongcheng until your hand is empty again."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Take the extra card when you have few cards left to defend during the opponent's turn."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "You may draw 1 card at the end of your turn.") },
        { "jijiu", Family::Guard, Effect::Skill, 3, Dimension::CardConversion, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use a red card as Peach outside your turn."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Save a red card for off-turn rescue instead of spending it as Slash with Wusheng."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "At low HP, save a spare red card to rescue yourself during the opponent's turn.") },
        { "lianying", Family::Guard, Effect::Skill, 3, Dimension::CardFlow, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "After losing all remaining hand cards at once, choose up to that many characters to draw one card each."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "When Zhiheng empties your hand, use Lianying to draw an extra card. Zhiheng still refills your hand if you decline."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use the last Jink in your hand to block an attack and choose yourself to draw.") },
        { BloodForSteelId, Family::Assault, Effect::BloodForSteel, 3, Dimension::OpeningHand,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Blood for Steel"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "In elite or boss battles, if you have at least 2 HP before opening effects, trade 1 opening HP for Slash and Duel."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "At 3 HP this puts you at 2, enough to trigger Last Stand Armor. Both starting attacks can benefit from Luoyi.") },
        { ArmoryId, Family::Assault, Effect::Armory, 3, Dimension::Equipment, QT_TRANSLATE_NOOP("RoguelikeRun", "Vanguard Armory"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Start each battle with Guding Blade equipped and draw 1 fewer random starting card."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Qixi can empty the opponent's hand first. Guding Blade then increases the damage of a Slash that hits.") },
        { EliteSpoilsId, Family::Strategy, Effect::EliteSpoils, 3, Dimension::OpeningHand, QT_TRANSLATE_NOOP("RoguelikeRun", "Spoils of the Elite"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "After an elite victory, make its extra starting card Dismantlement."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "This trades a random card for reliable disruption. Play Dismantlement early if you also take Jizhi.") },
        { YieldInitiativeId, Family::Strategy, Effect::YieldInitiative, 3, Dimension::TurnOrder, QT_TRANSLATE_NOOP("RoguelikeRun", "Yield the Initiative"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Let the opponent act first. Add Jink and Nullification to your opening hand."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Those cards cover a Slash or a trick, but you give the opponent the first chance to act. Armor reduces that risk.") },
        { LastStandId, Family::Guard, Effect::LastStand, 3, Dimension::Armor, QT_TRANSLATE_NOOP("RoguelikeRun", "Last Stand Armor"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Start with 2 extra armor if your opening HP is 2 or lower."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Blood for Steel may bring you into range. Healing above 2 HP before battle can switch the armor off.") },
        { FieldDressingId, Family::Guard, Effect::FieldDressing, 3, Dimension::Vitality, QT_TRANSLATE_NOOP("RoguelikeRun", "Field Dressing"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If wounded, start with 1 more HP and draw 1 fewer random starting card."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Trading a card for HP may save your run, but moving above 2 HP can switch off Last Stand Armor.") },
        { "tianyi", Family::Assault, Effect::Skill, 4, Dimension::Pindian, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Win a pindian to use an extra Slash this turn. If you do not win, you cannot use Slash this turn."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Save a high card for the pindian and keep a Slash to use afterward. Paoxiao already removes the Slash limit."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Keep a high card for the point duel and a Slash to use afterward if you win.") },
        { "shensu", Family::Assault, Effect::Skill, 4, Dimension::PhaseTrade, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use a distance-free Slash for each option taken: skip judgment and draw, or discard equipment and skip play."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Skipping judgment can dodge Supply Shortage, but you still lose your regular draw. Discard equipped gear to trigger Xiaoji."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Skip judgment to avoid a dangerous Lightning if the attack is worth giving up your normal draw.") },
        { SupplyRaidId, Family::Assault, Effect::SupplyRaid, 4, Dimension::HandPressure,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Supply Raid"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Both sides draw one fewer random starting card in every remaining battle."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Both sides lose a random card. Keep a guaranteed opening card such as one from Blood for Steel to fight with a smaller hand.") },
        { "tuxi", Family::Strategy, Effect::Skill, 4, Dimension::HandPressure, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "In a duel, trade one draw for an opponent's hand card if their nonempty hand has at least as many cards as yours."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Stealing can empty the opponent's hand for Guding Blade. If they already have fewer cards than you, take your regular draw."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Take their only hand card when you also have few cards and want a clearer attack.") },
        { "guidao", Family::Strategy, Effect::Skill, 4, Dimension::Judgment, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Replace a judgment card with one of your black cards and take the original."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use a spade to make Supply Shortage skip the opponent's draw. Spending an equipped black card can also trigger Xiaoji."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Use a club to replace the non-club judgment of Supply Shortage on yourself so you can still draw.") },
        { SiegeStoresId, Family::Strategy, Effect::SiegeStores, 4, Dimension::DelayedTrick,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Siege Stores"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Replace one random starting card with Supply Shortage in every remaining battle."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "A guaranteed Supply Shortage costs a random card and can fail on a club judgment. Guidao can replace that club with a spade.") },
        { "xiaoji", Family::Guard, Effect::Skill, 4, Dimension::Equipment, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "You may draw two cards when you lose a card from your equipment area."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Vanguard Armory gives you a weapon to lose. Replacing it can refill your hand, but you give up the old weapon's effect."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Replace a weapon whose effect you no longer need to get a chance to draw two cards.") },
        { "ganglie", Family::Guard, Effect::Skill, 4, Dimension::Retaliation, nullptr,
            QT_TRANSLATE_NOOP("RoguelikeRun", "You may judge after each point of damage taken. Red damages the source; black discards one of their cards."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Save Guidao for when a black judgment would take a valuable card. A black replacement gives up the chance to deal damage with Ganglie."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "When the opponent hits you with few cards left, the judgment may remove a card or damage them in return.") },
        { FieldTriageId, Family::Guard, Effect::FieldTriage, 4, Dimension::AfterBattle,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Field Triage"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If you already have this tactic and win a normal battle while wounded, recover 1 HP. It does not apply to past wins."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Take a normal route to recover after a win. Elite victories give better opening supplies, and recovery can switch off Last Stand Armor.") },
        { "tempered-edge", Family::Assault, Effect::Mastery, 5, Dimension::SlashTempo,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Tempered Edge"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Once per battle, the first direct damage from a Slash converted by Wusheng or Longdan deals 1 extra damage."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Save a red card or a Jink for a converted Slash that can get through. An ordinary Slash leaves this bonus available."),
            nullptr, nullptr, "expedition_tempered_edge", { "wusheng", "longdan" } },
        { "moonward", Family::Guard, Effect::Mastery, 5, Dimension::Armor,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Moonward"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Once per battle, gain 1 armor after Biyue first draws a card for you."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Taking Biyue's card gives you armor, but while you hold a card, Kongcheng cannot protect you."),
            nullptr, nullptr, "expedition_moonward", { "biyue" } },
        { "rapid-volley", Family::Assault, Effect::Augment, 6, Dimension::SlashTempo,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Rapid Volley"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "You can use 1 additional Slash during your play phase."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If you hold two Slashes, use the first to draw out a Jink and the second to keep attacking."),
            nullptr, nullptr, "expedition_rapid_volley" },
        { "returning-arrow", Family::Assault, Effect::Augment, 6, Dimension::SlashUse,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Returning Arrow"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "After a Slash you actively use resolves, draw 1 card, even if it was dodged."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "You can still refill your hand by attacking an opponent who is likely to have a Jink."),
            nullptr, nullptr, "expedition_returning_arrow" },
        { "battle-leech", Family::Assault, Effect::Augment, 6, Dimension::SlashDamage,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Battle Leech"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "After your Slash deals damage, recover 1 HP."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "When wounded, remove a likely Jink before attacking so the hit can heal you."),
            nullptr, nullptr, "expedition_battle_leech" },
        { "ink-strategy", Family::Strategy, Effect::Augment, 6, Dimension::TrickUse,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Ink Strategy"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "After a non-delayed trick you use resolves, draw 1 card."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Play Dismantlement while the opponent has a valuable card to remove and replenish your own hand."),
            nullptr, nullptr, "expedition_ink_strategy" },
        { "steady-supply", Family::Strategy, Effect::Augment, 6, Dimension::DrawPhase,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Steady Supply"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw 1 additional card in your draw phase."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Keeping your draw phase gives you a steady way to replace cards spent defending."),
            nullptr, nullptr, "expedition_steady_supply" },
        { "salvage-supply", Family::Strategy, Effect::Augment, 6, Dimension::EquipLoss,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Salvage Supply"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw 1 card for each card that leaves your equipment area."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Replacing a weapon you no longer need turns the old weapon into a fresh draw."),
            nullptr, nullptr, "expedition_salvage_supply" },
        { "equip-ward", Family::Guard, Effect::Augment, 6, Dimension::EquipEntry,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Equip Ward"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Gain 1 armor for each card that enters your equipment area."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Equip a weapon you can spare when you need armor for the opponent's next turn."),
            nullptr, nullptr, "expedition_equip_ward" },
        { "jink-supply", Family::Guard, Effect::Augment, 6, Dimension::JinkUse,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Jink Supply"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw 1 card for each Jink you use or play in response, once for the same Jink."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Keep a Jink for the opponent's Slash to prevent the hit and replace the card."),
            nullptr, nullptr, "expedition_jink_supply" },
        { "night-watch", Family::Guard, Effect::Augment, 6, Dimension::FinishPhase,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Night Watch"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "At your finish phase, gain 1 armor if you have none."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If damage stripped your armor, reaching the end of your next turn restores a point."),
            nullptr, nullptr, "expedition_night_watch" },
        { "feint-duel", Family::Assault, Effect::Augment, 6, Dimension::CardConversion,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Feint Duel"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "During your play phase, you can use a Jink from your hand as Duel."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Turn a spare Jink into Duel when you can afford to give up the defense. Ink Strategy also draws a card after Duel resolves."),
            nullptr, nullptr, "expedition_feint_duel" },
        { "dismantling-tools", Family::Strategy, Effect::Augment, 6, Dimension::CardConversion,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Dismantling Tools"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "During your play phase, you can use an equipment card from your hand or equipment area as Dismantlement."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Trade an equipped weapon you can spare for a Dismantlement. Salvage Supply can replace the equipment you spend with a draw."),
            nullptr, nullptr, "expedition_dismantling_tools" },
        { "skill-magnitude", Family::Strategy, Effect::SkillAugment, 7, Dimension::SkillMagnitude,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Skill Magnitude"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Add 1 to the effect amount of each supported skill you have."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Check the skills below to see what increases, such as the number of cards Yingzi draws or Jizhi reveals."),
            nullptr, nullptr, "expeditionmagnitude", {}, SkillAugment::Magnitude },
        { "skill-echo", Family::Assault, Effect::SkillAugment, 7, Dimension::SkillEcho,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Skill Echo"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "On your turn, the first skill-converted Slash or targeted non-delayed trick you use resolves twice with the same material."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Choose the first conversion carefully. For example, a Dismantlement converted by Qixi can remove a second card."),
            nullptr, nullptr, "expeditionecho", {}, SkillAugment::Echo },
        { "skill-salvage", Family::Guard, Effect::SkillAugment, 7, Dimension::SkillSalvage,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Skill Salvage"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Each turn, reclaim one paid material after the first card you use or play through a conversion skill that leaves paid material in the discard pile."),
            QT_TRANSLATE_NOOP("RoguelikeRun", "A black card spent on Qingguo can return to your hand after you defend during the opponent's turn."),
            nullptr, nullptr, "expeditionsalvage", {}, SkillAugment::Salvage }
    };
    return catalog;
}

QString upgradeDimension(const Upgrade &upgrade)
{
    return QString::fromLatin1(dimensionText(upgrade.dimension).id);
}

QString dimensionLabel(const Upgrade &upgrade)
{
    return translated(dimensionText(upgrade.dimension).label);
}

const Upgrade *findUpgrade(const QString &id, int version)
{
    for (const auto &upgrade : upgrades())
        if (upgrade.id == id && upgradeInVersion(upgrade, version))
            return &upgrade;
    return nullptr;
}

bool upgradeInVersion(const Upgrade &upgrade, int version)
{
    if (upgrade.version > version)
        return false;
    if (version < 6)
        return true;
    return upgrade.effect == Effect::Augment || upgrade.effect == Effect::Skill
        || upgrade.effect == Effect::Draw || upgrade.effect == Effect::Health || upgrade.effect == Effect::Armor
        || (version >= 7 && upgrade.effect == Effect::SkillAugment);
}

const QList<ComboRecipe> &comboRecipes()
{
    static const QList<ComboRecipe> recipes {
        { "wusheng", "paoxiao",
            QT_TRANSLATE_NOOP("RoguelikeRun", "Crimson Momentum"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Draw 1 card after your first Wusheng Slash resolves on each of your turns."),
            "expedition_red_momentum" },
        { SupplyRaidId, SiegeStoresId,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Supply Relay"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Once per battle, draw 1 card after a Supply Shortage you actively use is placed in a judgment area."),
            "expedition_supply_relay" },
        { ArmoryId, "xiaoji",
            QT_TRANSLATE_NOOP("RoguelikeRun", "Salvage Guard"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "Once per battle, gain 1 armor after you first lose a card from your equipment area."),
            "expedition_salvage_guard" },
        { FieldTriageId, FieldDressingId,
            QT_TRANSLATE_NOOP("RoguelikeRun", "Field Recovery"),
            QT_TRANSLATE_NOOP("RoguelikeRun", "If you win a normal battle while wounded and another battle remains, Field Triage recovers 2 HP instead of 1, up to your maximum."),
            {}, 1 }
    };
    return recipes;
}

bool knowsTactic(const General *hero, const QStringList &chosen, const QString &id)
{
    const auto *skill = Sanguosha->getSkill(id);
    if (hero && hero->hasSkill(id, false) && skill)
        return true;
    if (!chosen.contains(id))
        return false;
    const auto *upgrade = findUpgrade(id, 5);
    return upgrade && (upgrade->effect != Effect::Skill || (skill && !skill->property("OwnerOnly").toBool()));
}

QString upgradeSummary(const Upgrade &upgrade, int version)
{
    return translated(version >= 6 && upgrade.v6Summary ? upgrade.v6Summary : upgrade.summary);
}

QString upgradeInsight(const Upgrade &upgrade, const General *hero, const QStringList &chosen, int version)
{
    if (version >= 6)
        return translated(upgrade.v6Insight ? upgrade.v6Insight : upgrade.insight);
    const auto &id = upgrade.id;
    if ((id == "qixi" && has(hero, chosen, "qingguo")) || (id == "qingguo" && has(hero, chosen, "qixi")))
        return QCoreApplication::translate("RoguelikeRun",
            "Your black hand cards could serve either skill. A card spent on Dismantlement cannot be kept as Jink.");
    if ((id == "wusheng" && has(hero, chosen, "jijiu")) || (id == "jijiu" && has(hero, chosen, "wusheng")))
        return QCoreApplication::translate("RoguelikeRun",
            "Your red cards can attack as Slash on your turn or be saved as Peach for off-turn rescue.");
    if ((id == "biyue" || id == "lianying") && has(hero, chosen, "kongcheng"))
        return QCoreApplication::translate("RoguelikeRun",
            "You already have Kongcheng. Taking the optional card turns off its protection until your hand empties again.");
    if ((id == "qixi" && chosen.contains(ArmoryId)) || (id == ArmoryId && has(hero, chosen, "qixi")))
        return QCoreApplication::translate("RoguelikeRun",
            "Remove the opponent's last hand card with Qixi, then hit with Slash to earn Guding Blade's extra damage.");
    if ((id == FieldDressingId && chosen.contains(LastStandId))
        || (id == LastStandId && chosen.contains(FieldDressingId)))
        return QCoreApplication::translate("RoguelikeRun",
            "Your field dressing is applied before the armor check. Healing from 2 HP to 3 can prevent the extra armor.");
    if ((id == "shensu" && has(hero, chosen, "xiaoji")) || (id == "xiaoji" && has(hero, chosen, "shensu")))
        return QCoreApplication::translate("RoguelikeRun",
            "Discard a card from your equipment area to use Shensu and draw with Xiaoji. You skip the play phase, so keep the new cards for defense.");
    if ((id == SiegeStoresId && has(hero, chosen, "guidao")) || (id == "guidao" && chosen.contains(SiegeStoresId)))
        return QCoreApplication::translate("RoguelikeRun",
            "Keep a spade for Guidao. If Supply Shortage judges a club, replace it with the spade to deny the opponent's draw.");
    if ((id == "guidao" && has(hero, chosen, "ganglie")) || (id == "ganglie" && has(hero, chosen, "guidao")))
        return QCoreApplication::translate("RoguelikeRun",
            "On a red Ganglie judgment, choose between dealing damage and using Guidao to exchange for the red card and discard from the opponent.");
    if ((id == "xiaoji" && chosen.contains(ArmoryId)) || (id == ArmoryId && chosen.contains("xiaoji")))
        return QCoreApplication::translate("RoguelikeRun",
            "You open with Guding Blade. Replacing the weapon can draw two cards with Xiaoji, at the cost of its extra damage against an empty hand.");
    if ((id == SupplyRaidId && chosen.contains(BloodForSteelId)) || (id == BloodForSteelId && chosen.contains(SupplyRaidId)))
        return QCoreApplication::translate("RoguelikeRun",
            "Supply Raid removes a random card from each side. The Slash and Duel from Blood for Steel remain if you can pay the HP cost.");
    return translated(upgrade.insight);
}

QStringList skillAugmentSources(const Upgrade &upgrade, const General *hero, const QStringList &chosen, int version)
{
    if (version < 7 || !hero || upgrade.effect != Effect::SkillAugment)
        return {};
    const QStringList *profile = nullptr;
    switch (upgrade.skillAugment) {
    case SkillAugment::Magnitude: profile = &expeditionMagnitudeSkills(); break;
    case SkillAugment::Echo: profile = &expeditionEchoSkills(); break;
    case SkillAugment::Salvage: profile = &expeditionSalvageSkills(); break;
    case SkillAugment::None: return {};
    }

    QStringList sources;
    for (const auto &id : *profile) {
        const auto *skill = Sanguosha->getSkill(id);
        if (!skill)
            continue;
        if (upgrade.skillAugment == SkillAugment::Magnitude) {
            const auto *amount = dynamic_cast<const AmountSkillV2 *>(skill);
            if (!amount || amount->getBaseAmount() < 1 || amount->getBaseAmount() == std::numeric_limits<int>::max())
                continue;
        } else if (!dynamic_cast<const ViewAsSkillV2 *>(skill)) {
            continue;
        }
        bool owned = hero->hasSkill(id, false);
        for (const auto &chosenId : chosen) {
            const auto *selected = findUpgrade(chosenId, version);
            if (selected && ((selected->effect == Effect::Skill && selected->id == id
                    && !skill->property("OwnerOnly").toBool())
                || (selected->effect == Effect::Augment && id == QLatin1String(selected->battleSkill)))) {
                owned = true;
                break;
            }
        }
        if (owned)
            sources << id;
    }
    return sources;
}

QVariantList describeSkillAugment(const Upgrade &upgrade, const QStringList &sources)
{
    QVariantList changes;
    for (const auto &id : sources) {
        const auto *profile = findSkillProfile(id);
        if (!profile)
            continue;
        const QString text = translated(profile->previewText);
        QString before = text, after;
        if (upgrade.skillAugment == SkillAugment::Magnitude) {
            const auto *skill = dynamic_cast<const AmountSkillV2 *>(Sanguosha->getSkill(id));
            if (!skill)
                continue;
            const int base = expeditionMagnitudeBaseAmount(id, skill->getBaseAmount(), 2);
            before = text.arg(base);
            after = text.arg(base + 1);
        } else {
            after = upgrade.skillAugment == SkillAugment::Echo
                ? QCoreApplication::translate("RoguelikeRun", "The first eligible converted card you use on your turn resolves twice using the same material.")
                : QCoreApplication::translate("RoguelikeRun", "After the first eligible conversion each turn, reclaim one paid material still in the discard pile.");
        }
        changes << QVariantMap { { "skill", Sanguosha->translate(id) },
            { "before", before }, { "after", after } };
    }
    return changes;
}

QStringList requiredCards(Effect effect)
{
    switch (effect) {
    case Effect::BloodForSteel: return { "slash", "duel" };
    case Effect::Armory: return { "guding_blade" };
    case Effect::EliteSpoils: return { "dismantlement" };
    case Effect::YieldInitiative: return { "jink", "nullification" };
    case Effect::SiegeStores: return { "supply_shortage" };
    default: return {};
    }
}

OpeningProjection projectOpening(int hp, int maxHp, int armor, int draw, bool eliteSupply,
    bool difficultRoute, const QStringList &chosen)
{
    OpeningProjection opening { hp, armor, draw };
    if (chosen.contains(FieldDressingId) && opening.hp < maxHp) {
        ++opening.hp;
        --opening.draw;
    }
    if (chosen.contains(BloodForSteelId) && difficultRoute && hp >= 2) {
        --opening.hp;
        opening.hand << requiredCards(Effect::BloodForSteel);
    }
    if (chosen.contains(ArmoryId)) {
        --opening.draw;
        opening.equipment << requiredCards(Effect::Armory);
    }
    if (chosen.contains(EliteSpoilsId) && eliteSupply) {
        --opening.draw;
        opening.eliteSupplyReplaced = true;
        opening.hand << requiredCards(Effect::EliteSpoils);
    }
    if (chosen.contains(YieldInitiativeId)) {
        opening.heroStarts = false;
        opening.hand << requiredCards(Effect::YieldInitiative);
    }
    if (chosen.contains(SupplyRaidId)) {
        --opening.draw;
        opening.opponentDrawDelta = -1;
    }
    if (chosen.contains(SiegeStoresId)) {
        --opening.draw;
        opening.hand << requiredCards(Effect::SiegeStores);
    }
    if (chosen.contains(LastStandId) && opening.hp <= 2)
        opening.armor = qMin(999, opening.armor + 2);
    return opening;
}

QList<int> eligibleCards()
{
    return QSanCards::eligiblePhysicalCards(*Sanguosha, QStringLiteral("02p"), false, Sanguosha->getBanPackages());
}

bool containsCards(const QList<int> &pool, const QStringList &names)
{
    QSet<int> used;
    for (const auto &name : names) {
        const auto copies = availableCopies(pool, name, used);
        if (copies.isEmpty())
            return false;
        used.insert(copies.first());
    }
    return true;
}

std::optional<Opening> resolveOpening(const OpeningProjection &projection, const QList<int> &pool, quint64 seed)
{
    Opening opening { projection.hp, projection.armor, projection.draw, projection.heroStarts,
        projection.eliteSupplyReplaced, {}, {}, projection.opponentDrawDelta };
    GameRng rng;
    rng.seed(seed);
    QSet<int> used;
    const auto select = [&](const QStringList &names, QList<int> &ids) {
        for (const auto &name : names) {
            const auto copies = availableCopies(pool, name, used);
            if (copies.isEmpty())
                return false;
            const int id = copies.at(rng.bounded(int(copies.size())));
            ids << id;
            used.insert(id);
        }
        return true;
    };
    if (!select(projection.hand, opening.hand) || !select(projection.equipment, opening.equipment))
        return std::nullopt;
    return opening;
}

bool matchesOpening(const OpeningProjection &projection, const Opening &opening, const QList<int> &pool)
{
    if (opening.hp != projection.hp || opening.armor != projection.armor || opening.draw != projection.draw
        || opening.heroStarts != projection.heroStarts || opening.eliteSupplyReplaced != projection.eliteSupplyReplaced
        || opening.opponentDrawDelta != projection.opponentDrawDelta
        || cardNames(opening.hand) != projection.hand || cardNames(opening.equipment) != projection.equipment)
        return false;
    QSet<int> used;
    for (int id : opening.hand + opening.equipment) {
        if (!pool.contains(id) || used.contains(id))
            return false;
        used.insert(id);
    }
    return true;
}

QStringList cardNames(const QList<int> &ids)
{
    QStringList names;
    for (int id : ids)
        names << cardName(id);
    return names;
}

} // namespace QSanExpedition
