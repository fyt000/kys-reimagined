#include "BattleInitialization.h"
#include "BattleVariantUtil.h"
#include "BattleMath.h"
#include "BattleRuntimeState.h"

#include "ChessComboResolver.h"
#include "BattleLogSegments.h"
#include "BattleRuntimeEffects.h"
#include "../BattleStarStats.h"
#include "../ChessBattleEffectTypes.h"
#include "../Find.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace KysChess::Battle
{

namespace
{

struct TeamResolvedSetup
{
    struct ActiveComboRules
    {
        int comboId = -1;
        bool isAntiCombo = false;
        int comboPoints{};
        std::vector<int> memberUnitIds;
        std::span<const EffectRule> rules;
    };

    std::map<int, FightWinGrowthRule> fightWinGrowthByUnitId;
    std::map<int, BattleComboRuntimeFacts> membershipByUnitId;
    std::set<int> doubledNeigongUnitIds;
    std::vector<ActiveComboRules> activeComboRules;
    std::set<int> disguised;
    std::vector<ChessWeaponShare> weaponShares;
    std::map<int, int> protectedUnits;
    std::map<int, int> feudPartners;
};

std::string shieldLogText(const char* prefix, int shield)
{
    return std::format("{}{}護盾", prefix, shield);
}

std::vector<ChessComboResolverEquipmentRule> comboResolverEquipmentRules(
    const BattleSetup& setup)
{
    std::vector<ChessComboResolverEquipmentRule> result;
    for (const auto& equipment : setup.equipmentDefinitions)
    {
        if (!equipment.countsAsComboNames.empty())
        {
            result.push_back({equipment.itemId, {}, equipment.countsAsComboNames});
        }
    }
    for (const auto& synergy : setup.equipmentSynergies)
    {
        if (!synergy.countsAsComboNames.empty())
        {
            result.push_back({synergy.equipmentId, synergy.roleIds, synergy.countsAsComboNames});
        }
    }
    return result;
}

TeamResolvedSetup resolveTeamSetup(const BattleSetup& setup, std::span<const ResolvedChessCombo> groups)
{
    TeamResolvedSetup resolved;
    for (const auto& active : groups)
    {
        // Membership includes equipment even below the first threshold. Anti-combos
        // only list the winner, so their other candidates are recorded from the seeds.
        if (!active.isAntiCombo)
            for (const auto& contribution : active.contributions)
                for (int unitId : contribution.unitIds)
                    resolved.membershipByUnitId[unitId].addMember(active.id);
        if (active.activeThresholdIndex < 0)
        {
            continue;
        }

        const auto& comboDefinition = requireById(setup.comboDefinitions, active.id);
        const auto& threshold = comboDefinition.thresholds[active.activeThresholdIndex];

        std::vector<int> memberUnitIds;
        for (const auto& contribution : active.contributions)
        {
            for (const int unitId : contribution.unitIds)
            {
                memberUnitIds.push_back(unitId);
                if (threshold.doubleLowMidTierNeigong) resolved.doubledNeigongUnitIds.insert(unitId);
                auto& growth = resolved.fightWinGrowthByUnitId[unitId];
                growth.maxHp += threshold.fightWinGrowth.maxHp;
                growth.attack += threshold.fightWinGrowth.attack;
                growth.defence += threshold.fightWinGrowth.defence;
            }
        }
        std::ranges::sort(memberUnitIds);
        resolved.weaponShares.append_range(active.weaponShares);
        if (synergyTier(threshold.rules, SynergyMechanic::Disguise))
            resolved.disguised.insert_range(memberUnitIds);
        if (const int tier = synergyTier(threshold.rules, SynergyMechanic::Protector))
            for (int id : sharedComboBeneficiaries(groups, active)) resolved.protectedUnits[id] = tier;
        if (synergyTier(threshold.rules, SynergyMechanic::Feud) == 4)
            for (int id : sharedComboBeneficiaries(groups, active)) resolved.feudPartners[id] = active.id;
        resolved.activeComboRules.push_back({
            .comboId = active.id,
            .isAntiCombo = active.isAntiCombo,
            .comboPoints = active.effectiveMemberCount,
            .memberUnitIds = std::move(memberUnitIds),
            .rules = threshold.rules,
        });
    }

    return resolved;
}

void applyEquipmentEffects(
    BattleEffectRuleStore& rules,
    const BattleSetup& setup,
    const BattleRuntimeUnit& unit, const TeamResolvedSetup& team)
{
    const bool disguised = team.disguised.contains(unit.id);
    const auto share = std::ranges::find(team.weaponShares, unit.id, &ChessWeaponShare::unitId);
    const ChessWeaponShare unshared;
    const auto& sharing = share == team.weaponShares.end() ? unshared : *share;
    auto applyDefinition = [&](int itemId)
    {
        const auto* definition = tryFindBy(setup.equipmentDefinitions, itemId, &BattleSetupEquipmentDefinition::itemId);
        if (!definition)
        {
            return;
        }
        rules.append(
            {
                .kind = EffectSourceKind::Equipment,
                .sourceId = definition->itemId,
                .ownerUnitId = unit.id,
                .sourceTeam = unit.team,
            },
            definition->rules);
    };

    applyDefinition(unit.weaponId);
    applyDefinition(unit.armorId);
    for (int item : sharing.additionalWeapons) applyDefinition(item);
    for (const auto& synergy : setup.equipmentSynergies)
    {
        if (!sharing.appliesExclusive(synergy.roleIds, synergy.equipmentId, unit.realRoleId,
                unit.weaponId, unit.armorId, disguised))
        {
            continue;
        }
        rules.append(
            {
                .kind = EffectSourceKind::EquipmentSynergy,
                .sourceId = synergy.equipmentId,
                .ownerUnitId = unit.id,
                .sourceTeam = unit.team,
            },
            synergy.rules);
    }
}

void applyObtainedNeigongEffects(
    BattleEffectRuleStore& rules,
    const BattleSetup& setup,
    int team,
    int unitId,
    bool doubleLowMidTierNeigong)
{
    assert(team >= 0 && team < static_cast<int>(setup.obtainedNeigongMagicIdsByTeam.size()));
    for (int magicId : setup.obtainedNeigongMagicIdsByTeam[team])
    {
        const auto* definition = tryFindBy(setup.neigongDefinitions, magicId, &BattleSetupNeigongDefinition::magicId);
        if (!definition)
        {
            continue;
        }
        rules.append(
            {
                .kind = EffectSourceKind::Neigong,
                .sourceId = definition->magicId,
                .ownerUnitId = unitId,
                .sourceTeam = team,
            },
            doubleLowMidTierNeigong && isLowMidTierNeigong(definition->tier)
                ? definition->doubledRules : definition->rules);
    }
}

Pointf positionForCloneCell(const BattleGridTransform& gridTransform, int x, int y)
{
    return {
        static_cast<float>(-y * gridTransform.tileWidth + x * gridTransform.tileWidth + gridTransform.coordCount * gridTransform.tileWidth),
        static_cast<float>(y * gridTransform.tileWidth + x * gridTransform.tileWidth),
        0.0f,
    };
}

BattleSetupUnit cloneUnit(
    const BattleSetupUnit& source,
    int id,
    const BattleGridTransform& gridTransform,
    const BattleInitializationCloneSpawnCell& cell)
{
    // Start before equipment, growth and opening effects are applied.
    auto clone = source;
    clone.id = id;
    clone.cloneSourceUnitId = source.id;
    clone.grid = { cell.x, cell.y, 0 };
    clone.motion.position = positionForCloneCell(gridTransform, cell.x, cell.y);
    clone.animation = {};
    clone.operationCount = 0;
    clone.vitals.hp = clone.vitals.maxHp;
    clone.alive = true;
    clone.weaponId = -1;
    clone.armorId = -1;
    clone.chessInstanceId = -1;
    return clone;
}

class BattleStart
{
public:
    BattleStart(BattleRuntimeState& runtime, const BattleSetup& setup)
        : runtime_(runtime)
        , setup_(setup)
        , groups_{resolveBattleSetupCombos(setup, 0), resolveBattleSetupCombos(setup, 1)}
    {
    }

    BattleInitializationResult run()
    {
        runtime_.units.reserve(setup_.units.size());
        initializeUnits(setup_.units);
        dispatchBattleInitializedRules();
        for (const auto& seed : clones_)
            recordInitialStats(runtime_.units.require(seed.id));
        for (const auto& seed : setup_.units)
            recordInitialStats(runtime_.units.require(seed.id));
        return std::move(result_);
    }

private:
    void initializeUnits(std::span<const BattleSetupUnit> seeds);
    void dispatchBattleInitializedRules();
    void summonClones(std::span<const EffectCommand> commands);

    void recordInitialStats(const BattleRuntimeUnit& unit)
    {
        const auto& stats = starStatsByUnitId_.at(unit.id);
        result_.roleDeltas.push_back({
            unit.id, normalizeBattleStar(unit.star), unit.vitals, unit.stats,
            stats.fist, stats.sword, stats.knife, stats.unusual, stats.hidden,
        });
    }

    BattleRuntimeState& runtime_;
    const BattleSetup& setup_;
    std::array<std::vector<ResolvedChessCombo>, 2> groups_;
    std::vector<BattleSetupUnit> clones_;
    BattleInitializationResult result_;
    std::map<int, StarBoostedStats> starStatsByUnitId_;
};

void BattleStart::initializeUnits(std::span<const BattleSetupUnit> seeds)
{
    const std::array teams{resolveTeamSetup(setup_, groups_[0]), resolveTeamSetup(setup_, groups_[1])};
    for (const auto& seed : seeds)
    {
        BattleRuntimeUnitRecord record{seed};
        const auto& resolved = teams[record.team];
        if (seed.cloneSourceUnitId < 0)
        {
            if (const auto it = resolved.membershipByUnitId.find(record.id); it != resolved.membershipByUnitId.end())
                record.comboFacts = it->second;
            for (const auto& combo : setup_.comboDefinitions)
            {
                if (!combo.isAntiCombo) continue;
                if (std::ranges::contains(combo.memberRoleIds, record.realRoleId)
                    || std::ranges::contains(seed.learnedComboIds, combo.id))
                    record.comboFacts.addMember(combo.id);
            }
            applyEquipmentEffects(runtime_.effectRules, setup_, record, resolved);
        }
        else
            record.resetMovement();

        if (auto it = resolved.protectedUnits.find(record.id); it != resolved.protectedUnits.end())
            record.synergy.protectorTier = it->second;
        if (auto it = resolved.feudPartners.find(record.id); it != resolved.feudPartners.end())
        {
            record.synergy.feudTier = 4;
            record.synergy.feudComboId = it->second;
        }
        applyObtainedNeigongEffects(runtime_.effectRules, setup_, record.team, record.id,
            resolved.doubledNeigongUnitIds.contains(record.id));

        FightWinGrowthRule growth;
        if (const auto it = resolved.fightWinGrowthByUnitId.find(record.id);
            it != resolved.fightWinGrowthByUnitId.end())
            growth = it->second;
        const int statGrowthWins = seed.doubleWinGrowth ? seed.fightsWon * 2 : seed.fightsWon;
        const auto stats = computeStarBoostedStats(
            {record.vitals.maxHp, record.stats.attack, record.stats.defence, record.stats.speed,
                record.proficiency(1), record.proficiency(2), record.proficiency(3), record.proficiency(4),
                seed.hiddenWeapon},
            setup_.starGrowth, record.star, statGrowthWins, growth.maxHp, growth.attack, growth.defence,
            seed.amplifiedGrowthPercent);
        starStatsByUnitId_[record.id] = stats;
        record.vitals.hp = record.vitals.maxHp = stats.hp;
        record.stats = {stats.atk, stats.def, stats.spd};
        record.actPropertiesByMagicType = {record.proficiency(0), stats.fist, stats.sword, stats.knife, stats.unusual};
        record.vitals.mp = std::clamp(record.vitals.mp + seed.openingMp, 0, record.vitals.maxMp);
        if (seed.openingMp > 0 && seed.cloneSourceUnitId < 0)
        {
            BattleLogEvent log;
            log.type = BattleLogEventType::Status;
            log.sourceUnitId = log.targetUnitId = record.id;
            log.segments = battleLogText(std::format("天賦開場內力 +{}", seed.openingMp), BattleLogTextTone::Positive);
            result_.logEvents.push_back(std::move(log));
        }
        runtime_.units.append(std::move(record));
    }
    const auto isNewOwner = [&](int id) { return clones_.empty() || id >= clones_.front().id; };
    const auto bindTeam = [&](int team, const TeamResolvedSetup& resolved)
    {
        for (const auto& active : resolved.activeComboRules)
        {
            if (active.isAntiCombo)
            {
                runtime_.antiCombo.ids.insert(active.comboId);
            }
            const auto& ownerUnitIds = active.memberUnitIds;
            assert(!ownerUnitIds.empty());
            for (int ownerUnitId : ownerUnitIds)
            {
                if (isNewOwner(ownerUnitId))
                    runtime_.units.require(ownerUnitId).comboFacts.addApplied(active.comboId);
            }

            for (const auto& rule : active.rules)
            {
                const bool bindOnceForTeam = rule.bindOncePerTeam
                    || (rule.event == EffectEvent::BattleInitialized
                        && rule.selector.kind == EffectSelectorKind::Allies);
                const auto owners = bindOnceForTeam
                    ? std::span<const int>{ ownerUnitIds.data(), 1 }
                    : std::span<const int>{ ownerUnitIds };
                for (int ownerUnitId : owners)
                {
                    if (!isNewOwner(ownerUnitId)) continue;
                    runtime_.effectRules.append(
                        {
                            .kind = EffectSourceKind::Combo,
                            .sourceId = active.comboId,
                            .ownerUnitId = ownerUnitId,
                            .sourceTeam = team,
                            .comboPoints = active.comboPoints,
                        },
                        rule);
                }
            }
        }
    };

    bindTeam(0, teams[0]);
    bindTeam(1, teams[1]);
}

void BattleStart::dispatchBattleInitializedRules()
{
    std::vector<EffectUnitSnapshot> snapshots;
    snapshots.reserve(runtime_.units.size());
    for (const auto& record : runtime_.units.inIdOrder())
        snapshots.push_back(makeEffectUnitSnapshot(record));

    std::vector<EffectCommand> commands;
    BattleRuntimeRandom random(0);
    std::uint64_t eventOrdinal = 1;
    for (const auto& owner : snapshots)
    {
        EffectEventData event;
        event.event = EffectEvent::BattleInitialized;
        event.header.frame = runtime_.movement.frame;
        event.header.eventOrdinal = eventOrdinal++;
        event.header.owner = &owner;
        event.header.battle = BattleEffectReadView(snapshots);
        auto dispatched = BattleEffectSystem().dispatch(runtime_, event, random);
        commands.insert(commands.end(), std::make_move_iterator(dispatched.begin()),
            std::make_move_iterator(dispatched.end()));
    }

    summonClones(commands);
    if (!clones_.empty())
    {
        initializeUnits(clones_);
        const auto originalCount = commands.size();
        for (const auto& seed : clones_)
        {
            const auto& clone = runtime_.units.require(seed.id);
            snapshots.push_back(makeEffectUnitSnapshot(clone));
            // Use the same opening rolls and team grants. Resolve percentages below
            // against the clone's own unequipped stats, without rolling or summoning again.
            for (std::size_t i = 0; i < originalCount; ++i)
            {
                const auto& command = commands[i];
                const auto& meta = command.metadata;
                const auto& binding = meta.binding;
                if (meta.targetUnitId != seed.cloneSourceUnitId
                    || binding.kind == EffectSourceKind::Equipment
                    || binding.kind == EffectSourceKind::EquipmentSynergy
                    || std::holds_alternative<GenerateClonesAction>(command.value))
                    continue;
                const bool ownEffect = binding.ownerUnitId == seed.cloneSourceUnitId;
                if (ownEffect && binding.kind == EffectSourceKind::Combo
                    && !clone.comboFacts.hasApplied(binding.sourceId)
                    && runtime_.effectRules.rules()[meta.ruleOrder].rule().selector.kind == EffectSelectorKind::Self)
                    continue;
                auto copy = command;
                copy.metadata.targetUnitId = seed.id;
                if (ownEffect) copy.metadata.binding.ownerUnitId = seed.id;
                if (meta.eventSourceUnitId == seed.cloneSourceUnitId) copy.metadata.eventSourceUnitId = seed.id;
                commands.push_back(std::move(copy));
            }
        }
    }
    const BattleEffectReadView readView(snapshots);

    // Flat contributions and percentages share one base and round only once.
    auto& antiCombo = runtime_.antiCombo;
    std::map<std::pair<int, BattleAttribute>, BattleOpeningAttribute> totals;
    for (const auto& command : commands)
    {
        auto& target = runtime_.units.require(command.metadata.targetUnitId);
        std::visit(Overloaded{
            [&](const ModifyAttributeEffectCommand& attribute)
            {
                if (target.coreAttribute(attribute.attribute))
                    totals[{target.id, attribute.attribute}].add(attribute);
                else
                    CoreDetail::reduceEffectCommand(runtime_, command);
            },
            [&](const ModifyDamageEffectCommand&)
            {
                CoreDetail::reduceEffectCommand(runtime_, command);
            },
            [](const GenerateClonesAction&) {},
            [&](const PreventDeathAction& action)
            {
                auto& damage = target.damage;
                damage.deathPrevention = true;
                damage.deathPreventionFrames = std::max(damage.deathPreventionFrames, action.invincibilityFrames);
            },
            [&](const FeignDeathAction& action)
            {
                auto& death = target.damage.feignedDeath;
                assert(!death);
                death = BattleFeignedDeath{ .config = action, .binding = command.metadata.binding,
                    .ruleId = command.metadata.ruleId };
            },
            [&](const ConfigureSynergyAction& action)
            {
                auto& facts = target.synergy;
                const int id = command.metadata.binding.sourceId;
                switch (action.mechanic)
                {
                case SynergyMechanic::Disguise:
                case SynergyMechanic::ShareWeapons:
                case SynergyMechanic::Protector: break; // Resolved with the starting lineup.
                case SynergyMechanic::Feud: facts.feudTier = action.tier; facts.feudComboId = id; break;
                case SynergyMechanic::Frost: facts.frostTier = action.tier; facts.frostComboId = id; break;
                case SynergyMechanic::ChillImmunity: facts.chillImmune = true; break;
                case SynergyMechanic::NineYin:
                    facts.yinTier = action.tier;
                    facts.yinComboId = id;
                    if (const auto yin = SynergyRules::nineYin(action.tier); yin.share)
                        facts.combinedUntil = yin.combinedFrames;
                    break;
                case SynergyMechanic::Escape: facts.escape = true; break;
                case SynergyMechanic::Ensemble: facts.ensembleTier = action.tier; facts.ensembleComboId = id; break;
                case SynergyMechanic::ReturnWind: facts.windTier = action.tier; facts.windComboId = id; break;
                }
            },
            [&](const ConfigureGuardChargesAction& action)
            {
                assert(!target.guardCharges);
                target.guardCharges = BattleGuardCharges{action, action.initialCharges, runtime_.movement.frame};
            },
            [&](const ConfigurePoisonConversionAction& action)
            {
                assert(!target.poisonConversion);
                target.poisonConversion = BattlePoisonConversion{action, command.metadata.binding};
            },
            [](const ApplyStatusAction&) {},
            [](const ChangeResourceEffectCommand&) {},
            [](const auto&) { assert(false); },
        }, command.value);
    }

    const auto finalize = [&](const BattleSetupUnit& seed)
    {
        const int unitId = seed.id;
        auto& record = runtime_.units.require(unitId);
        const bool eligible = std::ranges::any_of(antiCombo.ids, [&](int comboId)
        {
            return record.comboFacts.isMember(comboId) || record.comboFacts.hasApplied(comboId);
        });
        for (const auto attribute : {BattleAttribute::MaxHp, BattleAttribute::Attack,
                                     BattleAttribute::Defence, BattleAttribute::Speed})
        {
            const auto key = std::pair{unitId, attribute};
            const auto it = totals.find(key);
            if (!eligible && it == totals.end()) continue;
            auto basis = it == totals.end() ? BattleOpeningAttribute{} : it->second;
            auto& value = *record.coreAttribute(attribute);
            basis.baseValue = value;
            value = basis.value();
            if (eligible) antiCombo.attributes.emplace(key, basis);
        }

        record.vitals.hp = record.vitals.maxHp;
        record.damage.lethalRecovery = seed.lethalRecovery;
        record.damage.strengthening = seed.openingStrengthening;
        record.status.statusShield += seed.openingStatusShield;
        if (seed.cloneSourceUnitId >= 0) return;
        if (seed.openingStatusShield > 0)
        {
            BattleLogEvent log;
            log.type = BattleLogEventType::Status;
            log.sourceUnitId = log.targetUnitId = unitId;
            log.segments = battleLogText(std::format("晚成突破：開場狀態護盾 {}",
                BattleTerms::formatBattleSeconds(seed.openingStatusShield)), BattleLogTextTone::Positive);
            result_.logEvents.push_back(std::move(log));
        }
        if (seed.openingStrengthening.attackCharges > 0 || seed.openingStrengthening.defenseCharges > 0)
        {
            const auto& strengthening = seed.openingStrengthening;
            BattleLogEvent log;
            log.type = BattleLogEventType::Status;
            log.sourceUnitId = log.targetUnitId = unitId;
            log.segments = battleLogText(
                std::format("天賦攻防強化：增傷{}% {}次、減傷{}% {}次（獨立消耗）",
                    strengthening.damagePercent, strengthening.attackCharges,
                    strengthening.damagePercent, strengthening.defenseCharges),
                BattleLogTextTone::Positive);
            result_.logEvents.push_back(std::move(log));
        }
    };
    for (const auto& seed : setup_.units) finalize(seed);
    for (const auto& seed : clones_) finalize(seed);

    // Percentage resources observe final maximum HP, after flat and percentage bonuses.
    for (auto& snapshot : snapshots)
        snapshot = makeEffectUnitSnapshot(runtime_.units.require(snapshot.id));
    for (auto& command : commands)
    {
        if (std::holds_alternative<ApplyStatusAction>(command.value))
        {
            CoreDetail::reduceEffectCommand(runtime_, command);
            continue;
        }
        auto* resource = std::get_if<ChangeResourceEffectCommand>(&command.value);
        if (!resource) continue;
        assert(resource->kind != ResourceChangeKind::Drain
            && resource->kind != ResourceChangeKind::Transfer);

        const auto* owner = readView.findUnit(command.metadata.binding.ownerUnitId);
        const auto* target = readView.findUnit(command.metadata.targetUnitId);
        assert(owner && target);
        EffectEventData event;
        event.event = EffectEvent::BattleInitialized;
        event.header.frame = runtime_.movement.frame;
        event.header.binding = command.metadata.binding;
        event.header.owner = owner;
        event.header.battle = readView;
        const auto& formula = std::get<InitializationResourceAmount>(resource->amount);
        const int amount = battleSaturatedAdd(
            BattleEffectSystem::evaluateNumber(formula.formula, event, *target),
            formula.additionalFormula ? BattleEffectSystem::evaluateNumber(*formula.additionalFormula, event, *target) : 0);
        assert(amount >= 0);
        resource->amount = amount;

        auto& recipient = runtime_.units.require(command.metadata.targetUnitId);
        const auto [unitId, before, after] = BattleEffectCommandSystem::changeResource(
            recipient, resource->resource, resource->kind, amount);
        if (resource->resource == BattleResource::Shield && after > before)
        {
            result_.logEvents.push_back({
                BattleLogEventType::Status,
                runtime_.movement.frame,
                command.metadata.binding.ownerUnitId,
                unitId,
                after - before,
                BattleLogCategory::Status,
                BattleLogPerspective::Targeted,
                battleLogText(
                    shieldLogText("獲取", after - before),
                    BattleLogTextTone::ShieldValue),
            });
        }
    }

    // Transfers retain the resolved opening grant, even if its source later changes stats.
    for (auto& command : commands)
    {
        const auto& binding = command.metadata.binding;
        if (binding.kind != EffectSourceKind::Combo || !antiCombo.ids.contains(binding.sourceId)
            || binding.ownerUnitId != command.metadata.targetUnitId)
            continue;
        const auto* attribute = std::get_if<ModifyAttributeEffectCommand>(&command.value);
        if ((attribute && runtime_.units.require(binding.ownerUnitId).coreAttribute(attribute->attribute))
            || std::holds_alternative<ChangeResourceEffectCommand>(command.value)
            || std::holds_alternative<ApplyStatusAction>(command.value))
            antiCombo.openingEffects.push_back(std::move(command));
    }
}

void BattleStart::summonClones(std::span<const EffectCommand> commands)
{
    std::map<int, int> cloneCountByTeam;
    std::set<int> cloneSourceOwnerUnitIds;
    for (const auto& command : commands)
    {
        if (const auto* action = std::get_if<GenerateClonesAction>(&command.value))
        {
            const auto& binding = command.metadata.binding;
            auto& count = cloneCountByTeam[binding.sourceTeam];
            count = std::max(count, action->count);
            cloneSourceOwnerUnitIds.insert(binding.ownerUnitId);
        }
    }
    if (cloneCountByTeam.empty()) return;

    // Rank the original roster, before star growth and opening effects.
    int nextRuntimeUnitId{};
    std::set<std::pair<int, int>> usedCloneCells;
    for (const auto& seed : setup_.units)
        nextRuntimeUnitId = std::max(nextRuntimeUnitId, seed.id + 1);
    for (const auto& [team, count] : cloneCountByTeam)
    {
        std::vector<const BattleSetupUnit*> candidates;
        for (const auto& seed : setup_.units)
        {
            if (seed.team == team && cloneSourceOwnerUnitIds.contains(seed.id))
                candidates.push_back(&seed);
        }
        const auto power = [](const BattleRuntimeUnit& unit)
        {
            return unit.vitals.maxHp + unit.stats.attack + unit.stats.defence;
        };
        std::ranges::sort(candidates, [&](const auto* left, const auto* right)
        {
            if (left->star != right->star) return left->star > right->star;
            if (power(*left) != power(*right)) return power(*left) > power(*right);
            return left->id < right->id;
        });

        // Prefer distinct chess instances, then allow duplicates before cycling.
        std::set<int> usedInstanceIds;
        std::vector<const BattleSetupUnit*> cloneCandidates;
        std::vector<const BattleSetupUnit*> duplicates;
        for (const auto* source : candidates)
        {
            if (source->chessInstanceId >= 0 && !usedInstanceIds.insert(source->chessInstanceId).second)
                duplicates.push_back(source);
            else
                cloneCandidates.push_back(source);
        }
        cloneCandidates.append_range(duplicates);

        int spawned = 0;
        for (const auto& cell : setup_.cloneCells)
        {
            if (spawned >= count || cloneCandidates.empty())
            {
                break;
            }
            if (cell.team >= 0 && cell.team != team)
            {
                continue;
            }
            if (!cell.walkable || cell.occupied)
            {
                continue;
            }
            if (!usedCloneCells.insert({ cell.x, cell.y }).second)
            {
                continue;
            }

            const auto& source = *cloneCandidates[spawned % cloneCandidates.size()];
            clones_.push_back(cloneUnit(source, nextRuntimeUnitId, runtime_.gridTransform, cell));
            // Resolve thresholds only on the lineup. Copies can receive natural or
            // learned combo effects without contributing another point.
            for (auto& group : groups_[team])
                for (auto& member : group.contributions)
                    if (member.naturalMember && std::ranges::contains(member.unitIds, source.id))
                        member.unitIds.push_back(nextRuntimeUnitId);
            result_.logEvents.push_back({
                BattleLogEventType::Status,
                runtime_.movement.frame,
                source.id,
                nextRuntimeUnitId,
                0,
                BattleLogCategory::Status,
                BattleLogPerspective::Targeted,
                logSegments<BattleLogTextTone::SkillName>(
                    "七截分身（落點 ",
                    std::pair{ BattleLogTextTone::ResourceValue, cell.x },
                    ", ",
                    std::pair{ BattleLogTextTone::ResourceValue, cell.y },
                    "）"),
            });
            ++nextRuntimeUnitId;
            ++spawned;
        }
    }
}

}  // namespace

std::vector<ResolvedChessCombo> resolveBattleSetupCombos(const BattleSetup& setup, int team)
{
    std::vector<ChessComboResolverUnit> roster;
    for (const auto& seed : setup.units)
    {
        if (seed.team == team)
            roster.push_back({seed.realRoleId, seed.star, seed.cost, seed.weaponId, seed.armorId, seed.id,
                seed.learnedComboIds});
    }
    return resolveChessCombos(roster, comboResolverEquipmentRules(setup), chessComboResolverDefinitions(setup.comboDefinitions),
        roster.empty() ? ChessComboModifiers{} : setup.comboModifiersByTeam[team]);
}

BattleInitializationResult initializeBattle(BattleRuntimeState& runtime, const BattleSetup& setup)
{
    return BattleStart(runtime, setup).run();
}

}  // namespace KysChess::Battle
