#ifndef KYS_SRC_BATTLE_STATUS_VFX_H
#define KYS_SRC_BATTLE_STATUS_VFX_H

#include "BattleWugongVfx.h"
#include "ChessBattleEffectTypes.h"

#include <array>
#include <map>
#include <memory_resource>
#include <optional>
#include <span>

namespace KysChess::Battle { struct BattleRuntimeUnitRecord; struct BattleContactChange; }

struct BattleFrost
{
    Pointf origin;
    int age{};
    int released = -1;
    bool shattered{};
    float spreadRadius{};
    static constexpr int MeltFrames = 13;
    static constexpr int BreakFrames = 24;
};

struct BattleStatusVfxUnit
{
    int unitId = -1;
    bool alive = true;
    std::array<int, static_cast<size_t>(KysChess::BattleStatusKind::Count)> marks{};
    int shield{};
    int statusShield{};
    int controlShield{};
    std::optional<BattleFrost> ice;
};

BattleStatusVfxUnit snapshotBattleStatusVfx(const KysChess::Battle::BattleRuntimeUnitRecord& record);

class BattleStatusVfx
{
public:
    // Store the brief visual response on the actor. Callers can sample it at
    // render time without tracking world positions or queuing one sprite per hit.
    class Pulses
    {
    public:
        void trigger(BattleCommonVfx clip, int frame);
        void contact(const KysChess::Battle::BattleContactChange& change, int frame);
        void transition(const BattleStatusVfxUnit& before, const BattleStatusVfxUnit& after, int frame);
        void shieldChanged(int before, int after, int frame);
        void clearActive() { active_ = {}; }
        std::optional<BattleVfxSprite> primary(int frame) const;
        std::optional<BattleVfxSprite> healing(int frame) const;

    private:
        struct Pulse
        {
            BattleCommonVfx clip{};
            int start{};
            int end{};
        };
        std::array<Pulse, 4> active_{};
        std::array<int, static_cast<size_t>(BattleCommonVfx::Count)> nextAllowedFrames_{};
    };

    void clear();
    void advanceTo(int frame);
    void synchronize(int frame, std::span<const BattleStatusVfxUnit> units,
        std::span<const KysChess::Battle::BattleLogEvent> events,
        std::span<const KysChess::Battle::BattleVisualEvent> visualEvents);
    std::pmr::vector<BattleVfxSprite> sprites(int unitId,
        std::pmr::memory_resource* memory = std::pmr::get_default_resource()) const;
    static BattleVfxSprite pulseSprite(BattleCommonVfx clip, int age, int duration = 0);
    const BattleFrost* frost(int unitId) const;
    static bool handlesRoleEffect(const KysChess::Battle::BattleVisualEvent& event);

private:
    struct Appearance
    {
        Pointf offset;
        float scale{};
        size_t channel{};
        int priority{};
        int durationFrames{};
        int repeatDelayFrames{};
    };
    struct Unit
    {
        BattleStatusVfxUnit current;
        std::optional<BattleFrost> release;
        Pulses pulses;
    };
    static Appearance appearance(BattleCommonVfx clip);
    void pulse(Unit& unit, BattleCommonVfx clip) { unit.pulses.trigger(clip, frame_); }
    int frame_ = -1;
    std::map<int, Unit> units_;
};

#endif // KYS_SRC_BATTLE_STATUS_VFX_H
