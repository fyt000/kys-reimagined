#include "ChessContentLoader.h"
#include "ChessGameContentData.h"

#include "BinaryCatalog.h"
#include "ChessBattleEffectParser.h"
#include "ChessBattleMapCatalog.h"
#include "ChessCatalogQueries.h"
#include "ChessCombo.h"
#include "ChessEquipment.h"
#include "ChessNeigong.h"
#include "ChineseConverter.h"
#include "GameVersion.h"
#include "Utf8Path.h"
#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <format>
#include <map>
#include <set>
#include <stdexcept>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace KysChess
{
namespace
{

bool isChessDataRoot(const std::filesystem::path& path)
{
    if (!std::filesystem::is_regular_file(path / "cc" / "STPhrases.txt"))
    {
        return false;
    }
    const auto roots = chessContentRootsForDataRoot(path);
    return (std::filesystem::is_regular_file(roots.configRoot / "chess_roles.bin")
            || std::filesystem::is_regular_file(roots.configRoot / "chess_roles.yaml"))
        && std::filesystem::is_regular_file(roots.configRoot / "chess_magics.yaml")
        && std::filesystem::is_regular_file(roots.configRoot / "chess_items.yaml");
}

bool loadStaticRoles(
    const std::filesystem::path& rolesPath,
    ChessGameContentData& data,
    const ChessDiagnosticSink& diagnostics)
{
    try
    {
        const auto root = YAML::LoadFile(pathToUtf8(rolesPath));
        const auto entries = root["角色列表"];
        if (!entries || !entries.IsSequence())
        {
            emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料", "角色設定檔缺少「角色列表」");
            return false;
        }
        const auto optionalInt = [](const YAML::Node& node, const char* key, int fallback = 0) {
            const auto field = node[key];
            return field ? field.as<int>() : fallback;
        };
        for (const auto& entry : entries)
        {
            ChessRoleDefinition definition;
            definition.ID = entry["角色ID"].as<int>();
            definition.HeadID = entry["頭像ID"].as<int>();
            definition.FighterID = entry["戰鬥圖ID"].as<int>();
            definition.Name = entry["名稱"].as<std::string>();
            if (const auto nick = entry["稱號"])
            {
                definition.Nick = nick.as<std::string>();
            }
            definition.Cost = entry["費用"].as<int>();
            definition.Sexual = optionalInt(entry, "性別");
            definition.MaxHP = entry["生命"].as<int>();
            definition.MPType = optionalInt(entry, "內力性質");
            definition.MaxMP = entry["內力"].as<int>();
            definition.Attack = entry["攻擊"].as<int>();
            definition.Speed = entry["輕功"].as<int>();
            definition.Defence = entry["防禦"].as<int>();
            definition.Medicine = optionalInt(entry, "醫療");
            definition.UsePoison = optionalInt(entry, "用毒");
            definition.Detoxification = optionalInt(entry, "解毒");
            definition.AntiPoison = optionalInt(entry, "抗毒");
            definition.Fist = optionalInt(entry, "拳掌");
            definition.Sword = optionalInt(entry, "御劍");
            definition.Knife = optionalInt(entry, "耍刀");
            definition.Unusual = optionalInt(entry, "特殊");
            definition.HiddenWeapon = optionalInt(entry, "暗器");
            definition.Knowledge = optionalInt(entry, "武學常識");
            definition.Morality = optionalInt(entry, "品德");
            definition.AttackWithPoison = optionalInt(entry, "攻擊帶毒");
            definition.AttackTwice = optionalInt(entry, "左右互搏");
            definition.Fame = optionalInt(entry, "聲望");
            definition.IQ = optionalInt(entry, "資質");
            if (const auto magics = entry["武功"])
            {
                if (!magics.IsSequence() || magics.size() != ROLE_MAGIC_COUNT)
                {
                    emitChessDiagnostic(
                        diagnostics,
                        ChessDiagnosticSeverity::Error,
                        "遊戲資料",
                        std::format("角色 {} 武功欄位格式無效", definition.ID));
                    return false;
                }
                for (int slot = 0; slot < ROLE_MAGIC_COUNT; ++slot)
                {
                    const auto pair = magics[slot];
                    if (!pair.IsSequence() || pair.size() != 2)
                    {
                        emitChessDiagnostic(
                            diagnostics,
                            ChessDiagnosticSeverity::Error,
                            "遊戲資料",
                            std::format("角色 {} 武功槽位 {} 格式無效", definition.ID, slot));
                        return false;
                    }
                    definition.MagicID[slot] = pair[0].as<int>();
                    definition.MagicPower[slot] = pair[1].as<int>();
                }
            }
            if (!data.roles.emplace(definition.ID, std::move(definition)).second)
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "遊戲資料",
                    std::format("角色 ID {} 重複", definition.ID));
                return false;
            }
        }
    }
    catch (const YAML::Exception& ex)
    {
        emitChessDiagnostic(
            diagnostics,
            ChessDiagnosticSeverity::Error,
            "遊戲資料",
            std::format("無法讀取角色設定檔 {}: {}", pathToUtf8(rolesPath), ex.what()));
        return false;
    }
    return true;
}

bool loadStaticMagics(
    const std::filesystem::path& magicsPath,
    ChessGameContentData& data,
    const ChessDiagnosticSink& diagnostics)
{
    try
    {
        const auto root = YAML::LoadFile(pathToUtf8(magicsPath));
        const auto entries = root["武功列表"];
        if (!entries || !entries.IsSequence())
        {
            emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料", "武學設定檔缺少「武功列表」");
            return false;
        }
        for (const auto& entry : entries)
        {
            ChessMagicDefinition definition;
            definition.ID = entry["武功ID"].as<int>();
            definition.Name = entry["名稱"].as<std::string>();
            definition.IconID = entry["圖示ID"].as<int>();
            if (definition.IconID < 0 && !definition.Name.empty())
            {
                emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料",
                    std::format("武功 {} 缺少圖示", definition.ID));
                return false;
            }
            definition.MagicType = entry["武功類型"].as<int>();
            definition.HurtType = entry["傷害類型"].as<int>();
            definition.TravelUnits = entry["行程單位"].as<int>();
            if (definition.TravelUnits < 0 || (!definition.Name.empty() && definition.TravelUnits == 0))
            {
                emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料",
                    std::format("武功 {} 行程單位無效：{}", definition.ID, definition.TravelUnits));
                return false;
            }
            const int attackForm = entry["攻擊形態"].as<int>();
            if (attackForm < 0 || attackForm > static_cast<int>(Battle::BattleAttackForm::Melee)
                || attackForm == static_cast<int>(Battle::BattleAttackForm::Fan))
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "遊戲資料",
                    std::format("武功 {} 攻擊形態無效：{}", definition.ID, attackForm));
                return false;
            }
            definition.AttackForm = static_cast<Battle::BattleAttackForm>(attackForm);
            if (definition.AttackForm == Battle::BattleAttackForm::Melee)
            {
                definition.Melee.pursuitSpeed = entry["近戰追擊基礎速度"].as<double>();
                definition.Melee.blinkReachUnits = entry["近戰閃擊距離單位"].as<int>();
                if (!(definition.Melee.pursuitSpeed > 0.0) || definition.Melee.blinkReachUnits <= 0)
                {
                    emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料",
                        std::format("武功 {} 近戰追擊速度或閃擊距離無效", definition.ID));
                    return false;
                }
            }
            definition.BattleProjectileSpeedPct = entry["彈速"].as<int>();
            if (const auto opening = entry["絕招開場內力百分比"])
            {
                definition.UltimateOpeningMpPct = opening.as<int>();
                if (definition.UltimateOpeningMpPct < 0 || definition.UltimateOpeningMpPct > 100)
                {
                    emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料",
                        std::format("武功 {} 絕招開場內力百分比須介於 0 至 100", definition.ID));
                    return false;
                }
            }
            definition.BattleVisualEffectID = entry["特效ID"].as<int>();
            definition.AttackSoundID = entry["出招音效"].as<int>();
            definition.HitSoundID = entry["命中音效"].as<int>();
            if (!definition.Name.empty() && definition.BattleVisualEffectID < 0)
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "遊戲資料",
                    std::format("武功 {} 缺少特效", definition.ID));
                return false;
            }
            if (!definition.Name.empty() && definition.AttackSoundID < 0)
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "遊戲資料",
                    std::format("武功 {} 缺少出招音效", definition.ID));
                return false;
            }
            if (!definition.Name.empty() && definition.HitSoundID < 0)
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "遊戲資料",
                    std::format("武功 {} 缺少命中音效", definition.ID));
                return false;
            }
            if (!data.magics.emplace(definition.ID, std::move(definition)).second)
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "遊戲資料",
                    std::format("武功 ID {} 重複", definition.ID));
                return false;
            }
        }
    }
    catch (const YAML::Exception& ex)
    {
        emitChessDiagnostic(
            diagnostics,
            ChessDiagnosticSeverity::Error,
            "遊戲資料",
            std::format("無法讀取武學設定檔 {}: {}", pathToUtf8(magicsPath), ex.what()));
        return false;
    }
    return true;
}

bool loadStaticItems(
    const std::filesystem::path& itemsPath,
    ChessGameContentData& data,
    const ChessDiagnosticSink& diagnostics)
{
    try
    {
        const auto root = YAML::LoadFile(pathToUtf8(itemsPath));
        const auto entries = root["物品列表"];
        if (!entries || !entries.IsSequence())
        {
            emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料", "物品設定檔缺少「物品列表」");
            return false;
        }
        for (const auto& entry : entries)
        {
            ChessItemDefinition definition;
            definition.id = entry["物品ID"].as<int>();
            definition.iconId = entry["圖示ID"].as<int>();
            if (definition.iconId < 0)
            {
                emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料",
                    std::format("物品 {} 缺少圖示", definition.id));
                return false;
            }
            definition.name = entry["名稱"].as<std::string>();
            definition.magicId = entry["練出武功ID"].as<int>();
            definition.equipType = entry["裝備類型"].as<int>();
            definition.itemType = entry["物品類型"].as<int>();
            if (!data.items.emplace(definition.id, std::move(definition)).second)
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "遊戲資料",
                    std::format("物品 ID {} 重複", definition.id));
                return false;
            }
        }
    }
    catch (const YAML::Exception& ex)
    {
        emitChessDiagnostic(
            diagnostics,
            ChessDiagnosticSeverity::Error,
            "遊戲資料",
            std::format("無法讀取物品設定檔 {}: {}", pathToUtf8(itemsPath), ex.what()));
        return false;
    }
    return true;
}

bool loadRoleCatalog(const std::filesystem::path& configRoot, ChessGameContentData& data,
    const ChessDiagnosticSink& diagnostics)
{
    const auto bin = configRoot / "chess_roles.bin";
    const auto yaml = configRoot / "chess_roles.yaml";
    // A developer may edit the YAML between builds. Packaged games only carry KROL.
    if (!std::filesystem::is_regular_file(bin) || (std::filesystem::is_regular_file(yaml)
        && std::filesystem::last_write_time(yaml) > std::filesystem::last_write_time(bin)))
        return loadStaticRoles(yaml, data, diagnostics);

    try
    {
        const auto bytes = BinaryCatalog::readCatalog(bin, {'K', 'R', 'O', 'L'}, 2);
        BinaryCatalog::BinaryReader reader(bytes);
        const auto count = reader.read<std::uint32_t>();
        static_assert(ROLE_MAGIC_COUNT == 6);
        for (std::uint32_t i = 0; i < count; ++i)
        {
            ChessRoleDefinition r;
            for (int* field : {&r.ID, &r.HeadID, &r.FighterID, &r.Cost, &r.Sexual, &r.MaxHP, &r.MPType, &r.MaxMP,
                     &r.Attack, &r.Speed, &r.Defence, &r.Medicine, &r.UsePoison, &r.Detoxification,
                     &r.AntiPoison, &r.Fist, &r.Sword, &r.Knife, &r.Unusual, &r.HiddenWeapon,
                     &r.Knowledge, &r.Morality, &r.AttackWithPoison, &r.AttackTwice, &r.Fame, &r.IQ})
                *field = reader.read<std::int32_t>();
            for (int slot = 0; slot < ROLE_MAGIC_COUNT; ++slot)
            {
                r.MagicID[slot] = reader.read<std::int32_t>();
                r.MagicPower[slot] = reader.read<std::int32_t>();
            }
            r.Name = reader.readString(reader.read<std::uint16_t>());
            r.Nick = reader.readString(reader.read<std::uint16_t>());
            if (!data.roles.emplace(r.ID, std::move(r)).second)
                throw std::runtime_error("角色 ID 重複");
        }
        if (!reader.atEnd()) throw std::runtime_error("角色目錄尾端資料異常");
        return true;
    }
    catch (const std::runtime_error& error)
    {
        emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "遊戲資料",
            std::format("無法讀取 {}: {}", pathToUtf8(bin), error.what()));
        return false;
    }
}

bool loadPoolRoleIds(
    const std::filesystem::path& path,
    std::vector<int>& roleIds,
    const ChessDiagnosticSink& diagnostics)
{
    roleIds.clear();
    try
    {
        const auto root = YAML::LoadFile(pathToUtf8(path));
        const auto roles = root["角色"];
        if (!roles || !roles.IsSequence())
        {
            emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "棋池配置", "缺少「角色」列表");
            return false;
        }
        for (const auto& role : roles)
        {
            const int roleId = role.as<int>();
            if (std::ranges::contains(roleIds, roleId))
            {
                emitChessDiagnostic(
                    diagnostics,
                    ChessDiagnosticSeverity::Error,
                    "棋池配置",
                    std::format("角色 ID {} 重複", roleId));
                return false;
            }
            roleIds.push_back(roleId);
        }
    }
    catch (const YAML::Exception& ex)
    {
        emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "棋池配置", std::format("無法讀取檔案 {}: {}", pathToUtf8(path), ex.what()));
        return false;
    }
    return true;
}

}

ChessContentRoots chessContentRootsForDataRoot(const std::filesystem::path& dataRoot)
{
    const auto canonicalDataRoot = std::filesystem::weakly_canonical(dataRoot);
    // A development stage belongs to its checkout. Packages keep their own config.
    const auto content = canonicalDataRoot.parent_path();
    const auto build = content.parent_path();
    const auto checkout = build.parent_path();
    if (canonicalDataRoot.filename() == "game" && content.filename() == "content"
        && build.filename() == "build" && std::filesystem::exists(checkout / ".git"))
    {
        return {canonicalDataRoot, std::filesystem::weakly_canonical(checkout / "config")};
    }
    if (canonicalDataRoot.filename() == "game-dev")
    {
        const auto parent = canonicalDataRoot.parent_path();
        const auto repositoryRoot = parent.filename() == "work"
            ? parent.parent_path()
            : parent;
        const auto repositoryConfig = repositoryRoot / "config";
        if (std::filesystem::is_regular_file(repositoryConfig / "chess_challenge.yaml"))
        {
            return {
                canonicalDataRoot,
                std::filesystem::weakly_canonical(repositoryConfig),
            };
        }
    }
    return {
        canonicalDataRoot,
        std::filesystem::weakly_canonical(canonicalDataRoot / "config"),
    };
}

ChessContentRoots discoverChessContentRoots(const std::filesystem::path& executablePath)
{
    const auto executableDirectory = std::filesystem::weakly_canonical(executablePath).parent_path();
    for (auto ancestor = executableDirectory;
         !ancestor.empty();
         ancestor = ancestor.parent_path())
    {
        const std::array candidates{
            ancestor,
            ancestor / "game",
            ancestor / "build" / "content" / "game",
            ancestor / "game-dev",
            ancestor / "work" / "game-dev",
        };
        for (const auto& candidate : candidates)
        {
            if (isChessDataRoot(candidate))
            {
                return chessContentRootsForDataRoot(candidate);
            }
        }
        // Stop at repository checkout boundary so a fresh checkout or worktree
        // never silently climbs into an unrelated parent checkout.
        if (std::filesystem::exists(ancestor / ".git") || ancestor == ancestor.root_path())
        {
            break;
        }
    }

    return chessContentRootsForDataRoot(executableDirectory.parent_path() / "game");
}

#ifdef _WIN32
std::filesystem::path currentExecutablePath()
{
    std::wstring buffer(32768, L'\0');
    const auto length = GetModuleFileNameW(
        nullptr,
        buffer.data(),
        static_cast<DWORD>(buffer.size()));
    assert(length > 0 && length < buffer.size());
    buffer.resize(length);
    return std::filesystem::path(buffer);
}
#endif

bool loadChessPoolRoleIds(
    const std::filesystem::path& path,
    std::vector<int>& roleIds,
    const ChessDiagnosticSink& diagnostics)
{
    return loadPoolRoleIds(path, roleIds, diagnostics);
}

bool loadChessNpcRoles(
    const std::filesystem::path& path,
    ChessGameContentData& data,
    const ChessTextConverter& toTraditional,
    const ChessDiagnosticSink& diagnostics)
{
    const auto fail = [&](std::string message) {
        emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "挑戰角色配置", std::move(message));
        return false;
    };
    try
    {
        const auto root = YAML::LoadFile(pathToUtf8(path));
        const auto entries = root["NPC角色"];
        if (!entries) return true;
        if (!entries.IsSequence()) return fail("「NPC角色」必須是列表");
        std::set<int> roleIds;
        for (const auto& entry : entries)
        {
            ChessRoleDefinition role;
            role.ID = entry["角色ID"].as<int>();
            role.Name = toTraditional(entry["名稱"].as<std::string>());
            role.Nick = toTraditional(entry["稱號"].as<std::string>());
            if (role.ID < 0 || !roleIds.insert(role.ID).second)
                return fail("NPC角色 ID 必須為非負整數且不得重複");
            if (std::ranges::contains(data.poolRoleIds, role.ID))
                return fail(std::format("NPC角色「{}」不可加入棋池", role.Name));
            const int appearanceRoleId = entry["外觀角色ID"].as<int>();
            const auto appearance = data.roles.find(appearanceRoleId);
            if (appearance == data.roles.end())
                return fail(std::format("NPC角色「{}」引用未知外觀角色 ID {}", role.Name, appearanceRoleId));
            role.HeadID = appearance->second.HeadID;
            role.FighterID = appearance->second.FighterID;
            role.Cost = entry["費用"].as<int>();
            role.MaxHP = entry["生命"].as<int>();
            role.MaxMP = entry["內力"].as<int>();
            role.MPType = entry["內力性質"].as<int>();
            role.Attack = entry["攻擊"].as<int>();
            role.Defence = entry["防禦"].as<int>();
            role.Speed = entry["輕功"].as<int>();
            if (entry["拳掌"]) role.Fist = entry["拳掌"].as<int>();
            if (entry["御劍"]) role.Sword = entry["御劍"].as<int>();
            if (entry["耍刀"]) role.Knife = entry["耍刀"].as<int>();
            if (entry["奇門"]) role.Unusual = entry["奇門"].as<int>();
            const int magicId = entry["武功"].as<int>();
            const int magicPower = entry["威力"].as<int>();
            if (role.Name.empty() || role.Cost < 1 || role.Cost > 5
                || role.MaxHP <= 0 || role.MaxMP <= 0 || role.Attack <= 0
                || role.Defence < 0 || role.Speed <= 0
                || role.Fist < 0 || role.Sword < 0 || role.Knife < 0 || role.Unusual < 0
                || role.MPType < 0 || role.MPType > 2 || magicPower <= 0)
                return fail(std::format("NPC角色「{}」的名稱或屬性數值無效", role.Name));
            if (magicId <= 0 || !data.magics.contains(magicId))
                return fail(std::format("NPC角色「{}」引用未知武功 ID {}", role.Name, magicId));
            for (int star = 1; star <= ROLE_MAGIC_COUNT / SLOTS_PER_STAR; ++star)
            {
                const int slot = RoleSave::getMagicSlotStart(star);
                role.MagicID[slot] = magicId;
                role.MagicPower[slot] = magicPower;
            }
            data.roles.insert_or_assign(role.ID, std::move(role));
        }
    }
    catch (const YAML::Exception& ex)
    {
        return fail(std::format("無法讀取 NPC角色配置 {}: {}", pathToUtf8(path), ex.what()));
    }
    return true;
}

bool validateChessBackboneConversions(
    const ChessGameContent& content,
    const ChessDiagnosticSink& diagnostics)
{
    if (!content.balance().allowsTalent(ChessTalentId::Backbone)) return true;

    const auto& talent = content.balance().talent(ChessTalentId::Backbone);
    bool valid = true;
    for (const int roleId : content.poolRoleIds())
    {
        const auto* role = content.role(roleId);
        if (!role || !talent.canConvertTier(role->Cost)) continue;
        const auto* stats = content.backboneCombatBase(roleId);
        if (!stats)
        {
            emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "中堅轉換",
                std::format("棋池缺少{}費棋子，無法計算目標屬性中位數。", talent.targetTier));
            return false;
        }
        if (stats->hp > 0 && stats->attack >= 0 && stats->defence >= 0 && stats->speed >= 0) continue;

        emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "中堅轉換",
            std::format("角色「{}」 (ID {}) 從{}費轉為{}費後的屬性無效（生命 {}、攻擊 {}、防禦 {}、輕功 {}）。生命須大於零，其餘屬性不得為負值。",
                role->Name, roleId, role->Cost, talent.targetTier, stats->hp, stats->attack, stats->defence, stats->speed));
        valid = false;
    }
    return valid;
}

static std::optional<Battle::BattleAttackTagConfig> loadChessAttackTags(
    const std::filesystem::path& path,
    const ChessDiagnosticSink& diagnostics)
{
    try
    {
        const auto root = YAML::LoadFile(pathToUtf8(path));
        const auto read = [&]<typename T>(const char* group, const char* key, T& output, T minimum, T maximum) {
            const auto section = root[group];
            const auto value = section.IsMap() ? section[key] : YAML::Node{};
            if (!value.IsScalar())
                throw std::runtime_error(std::format("缺少數值「{}.{}」", group, key));
            try
            {
                output = value.as<T>();
            }
            catch (const YAML::Exception&)
            {
                throw std::runtime_error(std::format("「{}.{}」須為數值", group, key));
            }
            if (!(output >= minimum && output <= maximum))
                throw std::runtime_error(std::format("「{}.{}」須介於 {} 與 {}", group, key, minimum, maximum));
        };

        Battle::BattleAttackTagConfig tags;
        read("近戰", "末段衰減百分比", tags.melee.travelDecayPct, 0, 100);
        read("近戰", "強化追擊間隔", tags.melee.strengthenedInterval, 1, 1000);
        read("近戰", "強化追擊威力百分比", tags.melee.strengthenedStrengthPct, 0, 1000);
        read("近戰", "濺射半徑單位", tags.melee.splashRadius, 0, 10000);
        read("近戰", "護身幀數", tags.melee.guardFrames, 0, 10000);
        read("近戰", "護身減傷百分比", tags.melee.guardReductionPct, 0, 100);
        read("遠程", "末段衰減百分比", tags.ranged.travelDecayPct, 0, 100);
        read("遠程", "絕招追加擊數", tags.ranged.ultimateFollowUp.count, 0, 100);
        read("遠程", "絕招追加每擊威力百分比", tags.ranged.ultimateFollowUp.strengthPct, 0, 1000);
        read("扇形", "末段衰減百分比", tags.fan.travelDecayPct, 0, 100);
        read("扇形", "普攻額外行程單位", tags.fan.normalExtraTravelUnits, -10000.0, 10000.0);
        read("扇形", "絕招額外行程單位", tags.fan.ultimateExtraTravelUnits, -10000.0, 10000.0);
        read("扇形", "半寬與距離比", tags.fan.slope, 0.0f, 10.0f);
        read("環形", "出招距離單位", tags.ring.castReachUnits, 1.0, 10000.0);
        read("環形", "末段衰減百分比", tags.ring.travelDecayPct, 0, 100);
        read("環形", "普攻半徑單位", tags.ring.normalRadiusUnits, 1.0, 10000.0);
        read("環形", "絕招半徑單位", tags.ring.ultimateRadiusUnits, 1.0, 10000.0);
        read("環形", "絕招主目標威力百分比", tags.ring.ultimatePrimaryStrengthPct, 0, 1000);
        read("連鎖", "末段衰減百分比", tags.chain.travelDecayPct, 0, 100);
        read("連鎖", "普攻跳數", tags.chain.normalBounces, 0, 100);
        read("連鎖", "絕招跳數", tags.chain.ultimateBounces, 0, 100);
        read("連鎖", "跳躍距離單位", tags.chain.bounceRangeUnits, 1, 10000);
        read("連鎖", "普攻每跳衰減百分點", tags.chain.normalFalloffPct, 0, 100);
        read("連鎖", "絕招每跳衰減百分點", tags.chain.ultimateFalloffPct, 0, 100);
        read("連鎖", "絕招首擊威力百分比", tags.chain.ultimateOpeningStrengthPct, 0, 1000);
        return tags;
    }
    catch (const std::runtime_error& ex)
    {
        emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "攻擊形態",
            std::format("無法讀取攻擊形態配置 {}: {}", pathToUtf8(path), ex.what()));
        return std::nullopt;
    }
}

std::optional<BalanceConfig> ChessContentLoader::loadBalance(const ChessContentLoadOptions& options)
{
    const auto root = std::filesystem::weakly_canonical(options.dataRoot);
    const auto configRoot = options.configRoot.empty()
        ? root / "config"
        : std::filesystem::weakly_canonical(options.configRoot);
    const auto balancePath = configRoot /
        std::format("chess_balance_{}.yaml", ChessBalance::difficultyConfigSuffix(options.difficulty));
    BalanceConfig balance;
    if (!loadBalanceConfig(
            pathToUtf8(balancePath),
            pathToUtf8(configRoot / "chess_challenge.yaml"),
            {},
            options.diagnostics,
            balance))
    {
        return std::nullopt;
    }
    return balance;
}

std::vector<std::string> ChessContentLoader::balanceConfigFiles(
    const ChessContentRoots& roots,
    Difficulty difficulty)
{
    return {
        pathToUtf8(roots.configRoot /
            std::format("chess_balance_{}.yaml", ChessBalance::difficultyConfigSuffix(difficulty))),
        pathToUtf8(roots.configRoot / "chess_talents.yaml"),
        pathToUtf8(roots.configRoot / "chess_challenge.yaml"),
    };
}

std::string ChessContentLoader::difficultyPoolFile(
    const ChessContentRoots& roots,
    Difficulty difficulty)
{
    return pathToUtf8(roots.configRoot /
        (difficulty == Difficulty::Easy ? "chess_pool_easy.yaml" : "chess_pool.yaml"));
}

std::string ChessContentLoader::subMapFile(const ChessContentRoots& roots)
{
    return pathToUtf8(roots.configRoot / "chess_submaps.yaml");
}

namespace
{
std::vector<std::string> sharedContentFiles(const ChessContentRoots& roots)
{
    return {
        pathToUtf8(roots.dataRoot / "cc" / "STPhrases.txt"),
        pathToUtf8(roots.dataRoot / "cc" / "STCharacters.txt"),
        pathToUtf8(roots.configRoot / "chess_roles.bin"),
        pathToUtf8(roots.configRoot / "chess_magics.yaml"),
        pathToUtf8(roots.configRoot / "chess_items.yaml"),
        pathToUtf8(roots.configRoot / "chess_attack_tags.yaml"),
        pathToUtf8(roots.configRoot / "chess_combos.yaml"),
        pathToUtf8(roots.configRoot / "chess_equipment.yaml"),
        pathToUtf8(roots.configRoot / "chess_neigong.yaml"),
        pathToUtf8(roots.configRoot / "chess_magic_effects.yaml"),
        pathToUtf8(roots.configRoot / "chess_maps.bin"),
        pathToUtf8(roots.dataRoot / "config" / "release.ini"),
    };
}
}

std::vector<std::string> ChessContentLoader::commonPrefetchFiles(const ChessContentRoots& roots)
{
    std::vector<std::string> paths{
        pathToUtf8(roots.configRoot / "chess_talents.yaml"),
        pathToUtf8(roots.configRoot / "chess_challenge.yaml"),
        subMapFile(roots),
    };
    for (const auto difficulty : {Difficulty::Easy, Difficulty::Normal, Difficulty::Hard})
        paths.push_back(pathToUtf8(roots.configRoot /
            std::format("chess_balance_{}.yaml", ChessBalance::difficultyConfigSuffix(difficulty))));
    const auto common = sharedContentFiles(roots);
    paths.insert(paths.end(), common.begin(), common.end());
    return paths;
}

std::vector<std::string> ChessContentLoader::contentFiles(
    const ChessContentRoots& roots, Difficulty difficulty)
{
    auto paths = sharedContentFiles(roots);
    paths.push_back(difficultyPoolFile(roots, difficulty));
    const auto balance = balanceConfigFiles(roots, difficulty);
    paths.insert(paths.end(), balance.begin(), balance.end());
    return paths;
}

ChessContentPreparation::ChessContentPreparation(ChessContentLoadOptions options)
    : options_(std::move(options))
{
    options_.dataRoot = std::filesystem::weakly_canonical(options_.dataRoot);
    options_.configRoot = options_.configRoot.empty() ? options_.dataRoot / "config"
                                                     : std::filesystem::weakly_canonical(options_.configRoot);
    data_.difficulty = options_.difficulty;

    const ChessTextConverter convert = [this](std::string_view text) { return converter_.convert(text); };
    // Keep steps small and in dependency order. In particular, validate maps
    // against the selected difficulty and apply equipment before neigong.
    steps_ = {
        [this] {
            if (converter_.init({pathToUtf8(options_.dataRoot / "cc" / "STPhrases.txt"),
                                 pathToUtf8(options_.dataRoot / "cc" / "STCharacters.txt")})) return true;
            emitChessDiagnostic(options_.diagnostics, ChessDiagnosticSeverity::Error, "文字轉換",
                std::format("無法載入 {} 的 STPhrases.txt 或 STCharacters.txt", pathToUtf8(options_.dataRoot / "cc")));
            return false;
        },
        [this] { return loadRoleCatalog(options_.configRoot, data_, options_.diagnostics); },
        [this] { return loadStaticMagics(options_.configRoot / "chess_magics.yaml", data_, options_.diagnostics); },
        [this] { return loadStaticItems(options_.configRoot / "chess_items.yaml", data_, options_.diagnostics); },
        [this] {
            auto tags = loadChessAttackTags(options_.configRoot / "chess_attack_tags.yaml", options_.diagnostics);
            if (!tags) return false;
            data_.attackTags = *tags;
            return loadChessPoolRoleIds(options_.configRoot /
                (options_.difficulty == Difficulty::Easy ? "chess_pool_easy.yaml" : "chess_pool.yaml"),
                data_.poolRoleIds, options_.diagnostics);
        },
        [this, convert] { return loadChessNpcRoles(options_.configRoot / "chess_challenge.yaml", data_, convert, options_.diagnostics); },
        [this] {
            if (options_.preloadedBalance) data_.balance = *options_.preloadedBalance;
            else
            {
                auto loaded = ChessContentLoader::loadBalance(options_);
                if (!loaded) return false;
                data_.balance = std::move(*loaded);
            }
            return true;
        },
        [this, convert] {
            data_.combos = loadChessCombos(pathToUtf8(options_.configRoot / "chess_combos.yaml"), convert, options_.diagnostics);
            return !data_.combos.empty();
        },
        [this, convert] {
            if (!loadChessEquipment(pathToUtf8(options_.configRoot / "chess_equipment.yaml"), convert, options_.diagnostics,
                    data_.equipment, data_.equipmentSynergies)) return false;
            for (const auto& equipment : data_.equipment)
            {
                auto& item = data_.items[equipment.itemId];
                if (!equipment.name.empty())
                {
                    item = ChessItemDefinition{.id = equipment.itemId, .equipType = equipment.equipType,
                        .itemType = 1, .name = equipment.name, .iconId = item.iconId};
                }
                if (equipment.iconId >= 0) item.iconId = equipment.iconId;
                if (item.id < 0 || item.iconId < 0)
                {
                    emitChessDiagnostic(options_.diagnostics, ChessDiagnosticSeverity::Error, "裝備配置",
                        std::format("裝備 {} 缺少物品或圖示", equipment.itemId));
                    return false;
                }
            }
            return true;
        },
        [this] { return loadChessNeigong(pathToUtf8(options_.configRoot / "chess_neigong.yaml"), data_.items,
                  data_.magics, options_.diagnostics, data_.neigongConfig, data_.neigong); },
        [this] { return loadMagicEffectsFile(pathToUtf8(options_.configRoot / "chess_magic_effects.yaml"),
                  data_.magicEffects, options_.diagnostics); },
        [this] { return ChessBattleMapCatalog::load(options_.configRoot, data_, options_.diagnostics); },
    };
}

std::optional<ChessGameContent> ChessContentPreparation::finish()
{
    ChessGameContent content(std::move(data_), loadGameVersion(options_.dataRoot));
    for (const auto& effect : content.magicEffects())
    {
        const auto* magic = content.magic(effect.magicId);
        if (!magic || magic->Name.empty())
        {
            emitChessDiagnostic(options_.diagnostics, ChessDiagnosticSeverity::Error, "武功效果",
                std::format("效果引用未知武功 ID {}", effect.magicId));
            return std::nullopt;
        }
    }
    if (content.balance().allowsTalent(ChessTalentId::Protagonist))
    {
        const auto& rules = content.balance().protagonist();
        const auto* hero = content.role(rules.protagonistRoleId);
        if (!hero || hero->Cost < 1 || hero->Cost > 5
            || std::ranges::contains(content.poolRoleIds(), hero->ID)
            || !std::ranges::any_of(content.combos(), [&](const ComboDef& combo) {
                return combo.id == rules.soloComboId && combo.isAntiCombo && !combo.isNpcOnly;
            })
            || !std::ranges::contains(content.balance().challenges, ChessProtagonist::challenge, &BalanceConfig::ChallengeDef::name)
            || !std::ranges::all_of(rules.disciplines, [&](int id) {
                const auto combo = std::ranges::find(content.combos(), id, &ComboDef::id);
                return combo != content.combos().end() && !combo->isAntiCombo && !combo->isNpcOnly;
            })
            || !std::ranges::all_of(std::array{1, 2, 3}, [&](int star) {
                return chessRoleMagicsForStar(content, *hero, star).size() == 2;
            }))
        {
            emitChessDiagnostic(options_.diagnostics, ChessDiagnosticSeverity::Error, "入局",
                "請檢查入局角色的費用、各星武功、本門、原配絕招羈絆及五絕論劍設定。入局角色不可加入棋池");
            return std::nullopt;
        }
    }
    if (!validateChessBackboneConversions(content, options_.diagnostics)
        || !validateChessPoolAttackForms(content, options_.diagnostics))
        return std::nullopt;
    emitChessDiagnostic(options_.diagnostics, ChessDiagnosticSeverity::Info, "遊戲內容", "不可變規則內容載入完成");
    return content;
}

std::optional<ChessGameContent> ChessContentLoader::load(const ChessContentLoadOptions& options)
{
    ChessContentPreparation loading(options);
    for (const auto& step : loading.steps())
        if (!step()) return std::nullopt;
    return loading.finish();
}

}
