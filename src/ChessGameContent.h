#ifndef KYS_SRC_CHESS_GAME_CONTENT_H
#define KYS_SRC_CHESS_GAME_CONTENT_H

#include "ChessReplayHash.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace KysChess
{

enum class Difficulty : std::uint8_t;
struct BalanceConfig;
struct ChessGameContentData;
struct ChessRoleDefinition;
struct ChessProtagonist;
struct ChessMagicDefinition;
struct ChessItemDefinition;
struct ChessBattleMapDefinition;
struct ChessBattlefieldDefinition;
struct ComboDef;
struct EquipmentDef;
struct EquipmentSynergyDef;
struct NeigongConfig;
struct NeigongDef;
struct ChessMagicEffectDefinition;
struct StatusBehaviorDefinition;

namespace Battle
{
struct BattleAttackTagConfig;
}

ChessSha256 statusBehaviorContentFingerprint(
    const StatusBehaviorDefinition& behavior);

struct ChessRoleCombatBase
{
    int hp{};
    int attack{};
    int defence{};
    int speed{};
};

struct ChessRoleCastSlots
{
    std::pair<const ChessMagicDefinition*, int> normal;
    std::pair<const ChessMagicDefinition*, int> ultimate;
    bool hasTwoAuthoredSkills{};
};

class ChessGameContent
{
public:
    explicit ChessGameContent(ChessGameContentData data, std::string gameVersion = "dev");

    Difficulty difficulty() const;

    const BalanceConfig& balance() const;
    const Battle::BattleAttackTagConfig& attackTags() const;

    const std::map<int, ChessRoleDefinition>& roles() const;

    const std::map<int, ChessMagicDefinition>& magics() const;

    const std::map<int, ChessItemDefinition>& items() const;

    const std::vector<int>& poolRoleIds() const;

    const std::vector<ComboDef>& combos() const;

    const std::vector<EquipmentDef>& equipment() const;

    const std::vector<EquipmentSynergyDef>& equipmentSynergies() const;

    const NeigongConfig& neigongConfig() const;

    const std::vector<NeigongDef>& neigong() const;

    const std::vector<ChessMagicEffectDefinition>& magicEffects() const;

    const std::map<int, ChessBattleMapDefinition>& battleMaps() const;
    const std::vector<int>& battleMapRotation() const { return battleMapRotation_; }

    const std::map<int, ChessBattlefieldDefinition>& battlefields() const;

    const std::string& gameVersion() const { return gameVersion_; }

    const ChessSha256& contentFingerprint() const { return contentFingerprint_; }

    std::shared_ptr<const ChessGameContent> withGameVersion(std::string gameVersion) const;

    const ChessRoleDefinition* role(int roleId) const;
    int effectiveTier(int roleId, int backboneConvertedRoleId) const;
    const ChessRoleCombatBase* backboneCombatBase(int roleId) const;
    ChessRoleCombatBase roleCombatBase(const ChessRoleDefinition& role, int tier) const;
    std::optional<ChessRoleCastSlots> roleCastSlots(const ChessRoleDefinition& role, int star, int tier,
        const ChessProtagonist* protagonist = nullptr) const;
    const ChessMagicDefinition* magic(int magicId) const;
    const ChessMagicEffectDefinition* magicEffect(int magicId) const;
    const ChessItemDefinition* item(int itemId) const;
    int itemIconId(int itemId) const;

private:
    struct BackboneConversion;
    using BackboneConversions = std::map<int, BackboneConversion>;
    BackboneConversions buildBackboneConversions() const;

    std::shared_ptr<const ChessGameContentData> data_;
    std::shared_ptr<const BackboneConversions> backboneConversions_;
    ChessSha256 contentFingerprint_{ };
    std::string gameVersion_;
    std::vector<int> battleMapRotation_;
};

std::vector<std::pair<const ChessMagicDefinition*, int>> chessRoleMagicsForStar(
    const ChessGameContent& content,
    const ChessRoleDefinition& role,
    int star);

}    //namespace KysChess

#endif // KYS_SRC_CHESS_GAME_CONTENT_H
