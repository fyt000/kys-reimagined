#include "BattleWugongVfx.h"
#include "ChessMagicDefinition.h"
#include "battle/BattlePresentation.h"
#include "ChessGameContent.h"

#include <glaze/json.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <map>
#include <numbers>
#include <unordered_map>
#include <utility>

namespace BattleVfxJsonFormat
{
constexpr auto kVfxJsonReadOptions = glz::opts{.error_on_unknown_keys = false};

struct ClipJson
{
    int start = 0;
    int count = 0;
    std::array<float, 2> scale{1.0f, 1.0f};
    float alpha = 1.0f;
};

struct WugongPhasesJson
{
    ClipJson cast;
    ClipJson flight;
    ClipJson impact;
    ClipJson dissipate;
    std::optional<ClipJson> strike;
    std::optional<ClipJson> pose;
    std::optional<ClipJson> emblem;
    std::optional<ClipJson> wave;
    std::optional<ClipJson> link;
    std::optional<ClipJson> spark;
    std::optional<ClipJson> meleeImpact;
    std::optional<ClipJson> chainImpact;
};

struct WugongPackageJson
{
    int version = 1;
    bool signature = false;
    std::array<int, 3> light{255, 255, 255};
    float bodyLength = 0.0f;
    std::optional<float> sparkTurns;
    std::optional<BattleRingVfx> ring;
    int chainImpactFrames{};
    std::string shadow;
    WugongPhasesJson phases;
};

struct CommonPackageJson
{
    int version = 1;
    std::map<std::string, ClipJson> clips;
};
} // namespace BattleVfxJsonFormat

namespace
{
using namespace BattleVfxJsonFormat;

BattleVfxClip toClip(const ClipJson& json)
{
    return {json.start, json.count, {json.scale[0], json.scale[1]}, json.alpha};
}

bool validClipRange(const ClipJson& clip, int frameCount)
{
    if (clip.start < 0 || clip.count <= 0) return false;
    if (frameCount >= 0 && clip.start > frameCount - clip.count) return false;
    return true;
}

constexpr std::array<std::pair<BattleCommonVfx, std::string_view>, static_cast<size_t>(BattleCommonVfx::Count)> CommonClipNames{{
    {BattleCommonVfx::Block, "block"},
    {BattleCommonVfx::Evade, "evade"},
    {BattleCommonVfx::DeathBlast, "death_blast"},
    {BattleCommonVfx::PoisonSpread, "poison_spread"},
    {BattleCommonVfx::AreaFire, "area_fire"},
    {BattleCommonVfx::AreaSand, "area_sand"},
    {BattleCommonVfx::AreaWard, "area_ward"},
    {BattleCommonVfx::MeleeContact, "melee_contact"},
    {BattleCommonVfx::GroundSlam, "ground_slam"},
    {BattleCommonVfx::StatusApplied, "status_applied"},
    {BattleCommonVfx::StatusTick, "status_tick"},
    {BattleCommonVfx::StatusRemoved, "status_removed"},
    {BattleCommonVfx::StatusBreak, "status_break"},
    {BattleCommonVfx::StatusMana, "status_mana"},
    {BattleCommonVfx::StatusGuard, "status_guard"},
    {BattleCommonVfx::CueHeal, "cue_heal"},
    {BattleCommonVfx::CuePositive, "cue_positive"},
    {BattleCommonVfx::CueCleanse, "cue_cleanse"},
    {BattleCommonVfx::CueSword, "cue_sword"},
    {BattleCommonVfx::CueGuardian, "cue_guardian"},
    {BattleCommonVfx::CueFire, "cue_fire"},
    {BattleCommonVfx::DefaultWave, "default_wave"},
}};

struct BattleVfxCatalogState
{
    BattleVfxMetadataReader reader;
    std::unordered_map<int, std::optional<BattleVfxProfile>> profiles;
    bool commonRead{};
    std::optional<BattleCommonVfxPackage> common;
};

BattleVfxCatalogState& catalogState()
{
    static BattleVfxCatalogState state;
    return state;
}

uint8_t clampByte(int value)
{
    return static_cast<uint8_t>(std::clamp(value, 0, 255));
}

} // namespace

std::string battleVfxGroupPath(int effectId)
{
    std::string path = "battle_vfx/";
    path += std::to_string(effectId);
    return path;
}

BattleCommonVfx battleAreaCommonVfx(KysChess::Battle::BattleAreaVisualStyle style)
{
    using KysChess::Battle::BattleAreaVisualStyle;
    switch (style)
    {
    case BattleAreaVisualStyle::Sand: return BattleCommonVfx::AreaSand;
    case BattleAreaVisualStyle::ProtectiveWard: return BattleCommonVfx::AreaWard;
    case BattleAreaVisualStyle::Fire: return BattleCommonVfx::AreaFire;
    }
    return BattleCommonVfx::AreaFire;
}

void collectBattleVfxGroups(std::set<std::string>& groups, int effectId)
{
    if (effectId >= 0) groups.insert(battleVfxGroupPath(effectId));
}

std::optional<BattleVfxProfile> parseBattleVfxProfile(int id, std::string_view json, int frameCount)
{
    if (json.empty()) return std::nullopt;
    WugongPackageJson raw;
    if (glz::read<kVfxJsonReadOptions>(raw, json)) return std::nullopt;
    if (!validClipRange(raw.phases.cast, frameCount) || !validClipRange(raw.phases.flight, frameCount)
        || !validClipRange(raw.phases.impact, frameCount) || !validClipRange(raw.phases.dissipate, frameCount))
        return std::nullopt;
    if (raw.phases.strike && !validClipRange(*raw.phases.strike, frameCount)) return std::nullopt;
    if (raw.phases.pose && raw.phases.emblem) return std::nullopt;
    const auto& subject = raw.phases.pose ? raw.phases.pose : raw.phases.emblem;
    if (subject && (!raw.phases.strike || !validClipRange(*subject, frameCount))) return std::nullopt;
    if (raw.phases.wave && !validClipRange(*raw.phases.wave, frameCount)) return std::nullopt;
    if (raw.ring && (!raw.phases.wave || raw.ring->width <= 0 || raw.ring->cycles <= 0)) return std::nullopt;
    if (raw.phases.meleeImpact && !validClipRange(*raw.phases.meleeImpact, frameCount)) return std::nullopt;
    if (raw.chainImpactFrames < 0 || (raw.chainImpactFrames && !raw.phases.link)) return std::nullopt;
    if (raw.phases.chainImpact && (!raw.chainImpactFrames || !validClipRange(*raw.phases.chainImpact, frameCount)))
        return std::nullopt;
    if (raw.phases.link && !validClipRange(*raw.phases.link, frameCount)) return std::nullopt;
    if (raw.phases.spark && (!raw.phases.link || !validClipRange(*raw.phases.spark, frameCount))) return std::nullopt;
    BattleVfxProfile profile;
    profile.id = id;
    profile.signature = raw.signature;
    profile.color = {clampByte(raw.light[0]), clampByte(raw.light[1]), clampByte(raw.light[2]), 255};
    profile.bodyLength = raw.bodyLength;
    profile.cast = toClip(raw.phases.cast);
    profile.flight = toClip(raw.phases.flight);
    profile.impact = toClip(raw.phases.impact);
    profile.dissipate = toClip(raw.phases.dissipate);
    if (raw.phases.strike) profile.strike = toClip(*raw.phases.strike);
    if (subject) profile.strikeSubject = toClip(*subject);
    profile.animatedEmblem = raw.phases.emblem.has_value();
    if (raw.phases.wave) profile.wave = toClip(*raw.phases.wave);
    profile.ring = raw.ring;
    profile.chainImpactFrames = raw.chainImpactFrames;
    if (raw.phases.link) profile.link = toClip(*raw.phases.link);
    if (raw.phases.spark) profile.spark = toClip(*raw.phases.spark);
    if (raw.phases.meleeImpact) profile.meleeImpact = toClip(*raw.phases.meleeImpact);
    if (raw.phases.chainImpact) profile.chainImpact = toClip(*raw.phases.chainImpact);
    profile.sparkTurns = raw.sparkTurns;
    if (raw.shadow == "shaft") profile.shadow = BattleVfxShadow::Shaft;
    else if (raw.shadow == "blade") profile.shadow = BattleVfxShadow::Blade;
    else if (!raw.shadow.empty()) return std::nullopt;
    return profile;
}

std::optional<BattleCommonVfxPackage> parseBattleCommonVfxPackage(std::string_view json, int frameCount)
{
    if (json.empty()) return std::nullopt;
    CommonPackageJson raw;
    if (glz::read<kVfxJsonReadOptions>(raw, json)) return std::nullopt;
    BattleCommonVfxPackage package;
    for (const auto& [clip, name] : CommonClipNames)
    {
        const auto found = raw.clips.find(std::string(name));
        if (found == raw.clips.end() || !validClipRange(found->second, frameCount)) return std::nullopt;
        package.clips[static_cast<size_t>(clip)] = toClip(found->second);
    }
    return package;
}

void setBattleVfxMetadataReader(BattleVfxMetadataReader reader)
{
    auto& state = catalogState();
    state.reader = std::move(reader);
    clearBattleVfxCache();
}

void clearBattleVfxCache()
{
    auto& state = catalogState();
    state.profiles.clear();
    state.common.reset();
    state.commonRead = false;
}

void invalidateBattleVfxGroup(std::string_view group)
{
    if (!group.starts_with("battle_vfx/")) return;
    auto& state = catalogState();
    if (group == BattleCommonVfxGroup)
    {
        state.common.reset();
        state.commonRead = false;
        return;
    }
    std::erase_if(state.profiles, [group](const auto& entry) { return battleVfxGroupPath(entry.first) == group; });
}

void registerBattleVfxProfile(BattleVfxProfile profile)
{
    catalogState().profiles[profile.id] = std::move(profile);
}

void registerBattleCommonVfxPackage(BattleCommonVfxPackage package)
{
    catalogState().common = std::move(package);
}

std::optional<BattleVfxProfile> battleWugongVfxProfile(int effectId)
{
    if (effectId < 0) return std::nullopt;
    auto& state = catalogState();
    if (const auto found = state.profiles.find(effectId); found != state.profiles.end())
        return found->second;
    if (!state.reader) return std::nullopt;
    const auto meta = state.reader(battleVfxGroupPath(effectId));
    auto parsed = parseBattleVfxProfile(effectId, meta.json, meta.frameCount);
    return state.profiles.emplace(effectId, std::move(parsed)).first->second;
}

const BattleVfxClip& battleWugongClip(const BattleVfxProfile& profile, BattleVfxPhase phase)
{
    switch (phase)
    {
    case BattleVfxPhase::Cast: return profile.cast;
    case BattleVfxPhase::Flight: return profile.flight;
    case BattleVfxPhase::Impact: return profile.impact;
    // The contact already plays impact. Use the skill's directional art for an unauthored swing.
    case BattleVfxPhase::Strike: return profile.strike ? *profile.strike : profile.flight;
    case BattleVfxPhase::Dissipate: return profile.dissipate;
    }
    std::unreachable();
}

BattleStrikeView battleStrikeView(const BattleVfxProfile& profile, Pointf screenDirection, int frame, int duration)
{
    const auto& clip = *profile.strikeSubject;
    const float x = screenDirection.x, y = screenDirection.y;
    if (profile.animatedEmblem)
    {
        // Reflect across the vertical axis and bank slightly, keeping the crest above the tail.
        const float facing = x < -.0001f ? -1.f : 1.f;
        const int index = std::clamp(frame * clip.count / duration, 0, clip.count - 1);
        return {clip.start + index, facing * y * .42f, {facing * clip.scale.x, clip.scale.y}};
    }
    // Undo the half-height projection of the authored views. Use the camera's
    // projected attack vector so the paper camera can turn around a fighter.
    const float turns = std::atan2(2.f * y, x) / (2.f * std::numbers::pi_v<float>);
    const int view = static_cast<int>(std::round(turns * clip.count));
    return {clip.start + (view + clip.count) % clip.count, 0.f, clip.scale};
}

const BattleVfxClip& battleImpactClip(const BattleVfxProfile& profile, KysChess::Battle::BattleAttackForm form)
{
    using enum KysChess::Battle::BattleAttackForm;
    if (form == Chain && profile.chainImpactFrames > 0 && profile.chainImpact) return *profile.chainImpact;
    if (form == Melee && profile.meleeImpact) return *profile.meleeImpact;
    return profile.impact;
}

int battleVfxFrame(const BattleVfxClip& clip, BattleVfxPhase phase, float frame, int duration)
{
    if (clip.count <= 0 || duration <= 0) return -1;
    const int local = phase == BattleVfxPhase::Flight
        ? std::max(0, int(frame)) % clip.count
        : std::clamp(int(frame * clip.count / duration), 0, clip.count - 1);
    return clip.start + local;
}

float battleWugongBodyLength(const BattleVfxProfile& profile)
{
    return profile.bodyLength * profile.flight.scale.x;
}

BattleVfxClip battleCommonVfxClip(BattleCommonVfx clip)
{
    auto& state = catalogState();
    if (!state.common && !state.commonRead && state.reader)
    {
        state.commonRead = true;
        const auto meta = state.reader(BattleCommonVfxGroup);
        state.common = parseBattleCommonVfxPackage(meta.json, meta.frameCount);
    }
    if (!state.common) return {};
    return state.common->clips[static_cast<size_t>(clip)];
}

void mapBattleWugongVisuals(KysChess::Battle::BattlePresentationFrame& frame,
    const KysChess::ChessGameContent& content)
{
    using namespace KysChess::Battle;
    const auto magicFor = [&](int skillId) -> const KysChess::ChessMagicDefinition& {
        const auto* magic = content.magic(skillId);
        assert(magic && magic->BattleVisualEffectID >= 0);
        return *magic;
    };
    for (auto& event : frame.visualEvents)
    {
        if (event.skillId < 0) continue;
        const auto& magic = magicFor(event.skillId);
        if (event.impactEffectSoundId == magic.BattleVisualEffectID && magic.HitSoundID >= 0)
            event.impactEffectSoundId = magic.HitSoundID;
        switch (event.type)
        {
        case BattleVisualEventType::PullContact:
            event.visualEffectId = magic.BattleVisualEffectID;
            break;
        default: break;
        }
    }
    for (auto& log : frame.logEvents)
        if (log.type == BattleLogEventType::Damage && log.skillId >= 0)
            log.visualEffectId = magicFor(log.skillId).BattleVisualEffectID;
}
