#ifndef EFFECTS_POLICY_H
#define EFFECTS_POLICY_H

#include "effects-profile.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

// The only place in the GUI that asks "is this effect allowed".
//
// Never scatter this across UI code:
//
//     #ifdef Q_OS_LINUX
//         skipAnimation();
//     #endif
//
// Always ask this policy instead. A profile may only narrow: what the user turned
// off in settings, even the Full profile will not turn back on.
//
// Lifetime: main() calls initialize() after QApplication and before any UI.
// Call sites that ask before initialize() get the default profile (Full) and do not crash.
class VisualEffectsPolicy
{
public:
    static VisualEffectsPolicy &instance();

    // Usually qApp->arguments(). Priority: CLI, user settings, then default.
    void initialize(const QStringList &arguments);
    bool isInitialized() const { return m_initialized; }

    // Room size must not silently override a player's Full/Reduced/None choice.
    EffectsProfile profile() const { return m_profile; }
    QString profileName() const { return EffectsProfileContract::profileName(profile()); }
    QString source() const { return m_source; }
    QString resolutionError() const { return m_error; }

    // Used by the settings dialog; applies immediately and persists when persist=true.
    void setProfile(EffectsProfile profile, bool persist);

    // ── Feature gate ────────────────────────────────────────────────────
    bool animationsEnabled() const;
    bool spineEnabled() const;
    bool gifEnabled() const;
    // Reduced uses only the first frame: the objects are still created (the character frame must not vanish for lack of a GIF) but never played.
    bool gifPlaybackAllowed() const;
    bool videoEnabled() const;
    // Video drawn as an in-game effect (the indicator line). Follows the profile only:
    // EnableBackgroundVideo is the home background clip's switch, not a veto on effects.
    bool effectVideoEnabled() const;
    bool qmlEffectsEnabled() const;
    bool decorativeDelayAllowed() const;
    // Shortcut for profile == None: skip the animation, go straight to the final state + completeNow().
    bool immediate() const { return profile() == EffectsProfile::None; }

    // Duration of purely decorative animations. None -> 0, Reduced -> noticeably shortened, Full -> original value.
    int scaledDuration(int durationMs) const;
    // Decorative delays (QTimer::singleShot and the like). None -> 0.
    int scaledDelay(int delayMs) const;

    // ── Instrumentation ─────────────────────────────────────────────────
    // The effects smoke uses these counters to verify that "NONE really creates no
    // Spine / QMovie / video objects" and that "REDUCED loads fewer high-cost effects than FULL".
    enum Counter {
        SpineItemsCreated,
        MovieObjectsCreated,
        QmlOverlaysCreated,
        VideoObjectsCreated,
        AnimationsStarted,
        AnimationsSkipped,
        DecorativeDelaysSkipped,
        CounterCount
    };
    void note(Counter counter);
    quint64 counter(Counter counter) const;
    void resetCounters();
    QJsonObject countersJson() const;
    QJsonObject describe() const;

private:
    VisualEffectsPolicy() = default;

    EffectsProfile m_profile = EffectsProfileContract::defaultProfile();
    QString m_source = QStringLiteral("default");
    QString m_error;
    bool m_initialized = false;
    quint64 m_counters[CounterCount] = {};
};

#define G_EFFECTS VisualEffectsPolicy::instance()

#endif
