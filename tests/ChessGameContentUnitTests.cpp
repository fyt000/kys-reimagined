#include "ChessDiagnostics.h"
#include "ChessGameContentData.h"
#include "battle/BattleRuntimeSession.h"
#include "ChessContentLoader.h"
#include "ChineseConverter.h"
#include "Utf8Path.h"
#include "ChessBattleMapCatalog.h"
#include "ChessGameContent.h"
#include "ChessNeigong.h"
#include "ChessPreparedBattleAnalysis.h"
#include "BattleSetupFactory.h"
#include "battle/BattleRuntimeState.h"
#include "GameVersion.h"
#include "YamlFile.h"

#include <zlib.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <format>
#include <string>
#include <string_view>
#include <vector>

using namespace KysChess;

TEST_CASE("difficulty display keeps the selected menu labels", "[chess][content][presentation]")
{
    CHECK(std::string_view(ChessBalance::difficultyDisplayNameTraditional(Difficulty::Easy)) == "簡單");
    CHECK(std::string_view(ChessBalance::difficultyDisplayNameTraditional(Difficulty::Normal)) == "標準");
    CHECK(std::string_view(ChessBalance::difficultyDisplayNameTraditional(Difficulty::Hard)) == "困難");
}

namespace
{

ChessGameContentData syntheticContentData(Difficulty difficulty)
{
    ChessGameContentData data;
    data.difficulty = difficulty;
    data.balance.initialMoney = difficulty == Difficulty::Easy ? 20 : 12;

    ChessRoleDefinition first;
    first.ID = 20;
    first.Name = "角色乙";
    first.Cost = 2;
    first.MaxHP = 500;
    first.Attack = 40;
    data.roles.emplace(first.ID, first);

    ChessRoleDefinition second;
    second.ID = 10;
    second.Name = "角色甲";
    second.Cost = 1;
    second.MaxHP = 400;
    second.Attack = 30;
    data.roles.emplace(second.ID, second);

    ChessMagicDefinition magic;
    magic.ID = 5;
    magic.Name = "測試武功";
    magic.MagicType = 1;
    magic.AttackForm = Battle::BattleAttackForm::Ranged;
    magic.TravelUnits = 288;
    data.magics.emplace(magic.ID, magic);

    data.items.emplace(9, ChessItemDefinition{9, -1, 0, 1, "測試裝備"});

    ComboDef secondCombo;
    secondCombo.id = 2;
    secondCombo.name = "羈絆乙";
    secondCombo.memberRoleIds = {20};
    secondCombo.thresholds.push_back({1, "啟動", {}});
    data.combos.push_back(secondCombo);

    ComboDef firstCombo;
    firstCombo.id = 1;
    firstCombo.name = "羈絆甲";
    firstCombo.memberRoleIds = {10};
    firstCombo.thresholds.push_back({1, "啟動", {}});
    data.combos.push_back(firstCombo);

    EquipmentDef laterEquipment;
    laterEquipment.itemId = 9;
    laterEquipment.tier = 1;
    laterEquipment.equipType = 0;
    data.equipment.push_back(laterEquipment);

    EquipmentDef earlierEquipment;
    earlierEquipment.itemId = 3;
    earlierEquipment.tier = 1;
    earlierEquipment.equipType = 1;
    data.equipment.push_back(earlierEquipment);

    EffectRule effectRule;
    effectRule.id = {1};
    effectRule.event = EffectEvent::BattleInitialized;
    ModifyAttributeAction modifier;
    modifier.attribute = BattleAttribute::Attack;
    modifier.amount.flat = 10;
    modifier.operation = AttributeOperation::FlatAdd;
    effectRule.actions.push_back({modifier});
    ChessMagicEffectDefinition effect;
    effect.magicId = magic.ID;
    effect.name = "顯示名稱";
    effect.purpose = "作者備註";
    effect.rules.push_back(std::move(effectRule));
    data.magicEffects.push_back(std::move(effect));
    return data;
}

// 測試自有天賦目錄樣本：欄位結構對齊正式設定，數值皆為測試所有。
constexpr std::string_view talentsFixtureText = R"(棋手天賦:
  神兵:
    說明: 測試神兵說明
  晚成:
    說明: 測試晚成說明
    突破勝場: 10
    提醒剩餘戰鬥: 15
    各費開場狀態護盾: [80, 40, 20, 0, 0]
  賭徒:
    說明: 測試賭徒說明
    開局額外禁棋:
      次數: 2
      最低費用: 1
      最高費用: 2
    賭運:
      累積截止關卡: 20
      目標最低費用: 1
      目標最高費用: 3
      每次增加層數: 1
      每層觸發機率百分點: 10
      層數上限: 5
      觸發後生命: 30
      無敵幀數: 60
  中堅:
    說明: 測試中堅說明
    目標費用: 3
    各費武功威力偏移:
      - {普攻威力偏移: 5, 絕招威力偏移: 12}
      - {普攻威力偏移: 2, 絕招威力偏移: 8}
      - {普攻威力偏移: 0, 絕招威力偏移: 0}
      - {普攻威力偏移: -3, 絕招威力偏移: -10}
      - {普攻威力偏移: -5, 絕招威力偏移: -15}
    額外星級加成:
      每顆開場內力: 12
      每顆強化次數: 2
      強化傷害百分比: 37
      計算上限: 6
    刷新保證:
      觸發星級: 2
      每次數量: 2
  合縱:
    說明: 測試合縱說明
    開局羈絆加點: 1
    高階門檻:
      最低門檻: 7
      降低人數: 2
  入局:
    說明: 測試入局說明
    角色ID: 432
    本門羈絆ID: [82, 71]
    原配絕招羈絆ID: 90
)";

class TemporaryConfigDirectory
{
public:
    TemporaryConfigDirectory()
        : path_(std::filesystem::temp_directory_path()
            / pathFromUtf8(std::format(
                "自走棋 測試-{}",
                std::chrono::steady_clock::now().time_since_epoch().count())))
    {
        std::filesystem::create_directories(path_);
        std::ofstream output(path_ / "chess_talents.yaml", std::ios::binary);
        output << talentsFixtureText;
    }

    ~TemporaryConfigDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    std::filesystem::path write(std::string_view name, std::string_view content) const
    {
        const auto path = path_ / name;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary);
        output << content;
        return path;
    }

    const std::filesystem::path& path() const
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

}

TEST_CASE("immutable content keeps independent difficulty snapshots", "[chess][content]")
{
    const ChessGameContent easy(syntheticContentData(Difficulty::Easy));
    const ChessGameContent hard(syntheticContentData(Difficulty::Hard));

    CHECK(easy.difficulty() == Difficulty::Easy);
    CHECK(hard.difficulty() == Difficulty::Hard);
    CHECK(easy.balance().initialMoney == 20);
    CHECK(hard.balance().initialMoney == 12);
    CHECK(easy.role(10)->Name == "角色甲");
    CHECK(hard.role(20)->Name == "角色乙");
    CHECK(easy.gameVersion() == "dev");
    CHECK(hard.gameVersion() == "dev");
}

TEST_CASE("star skill selection ignores empty slots even when magic zero exists", "[chess][content]")
{
    auto data = syntheticContentData(Difficulty::Normal);
    ChessMagicDefinition emptySlotMagic;
    emptySlotMagic.ID = 0;
    emptySlotMagic.Name = "普通攻擊";
    data.magics.emplace(0, emptySlotMagic);
    const ChessGameContent content(std::move(data));
    ChessRoleDefinition role;

    for (int star = 1; star <= 3; ++star)
    {
        CHECK(chessRoleMagicsForStar(content, role, star).empty());
        const int slot = RoleSave::getMagicSlotStart(star);
        role.MagicID[slot] = 5;
        role.MagicPower[slot] = 800;
        const auto magics = chessRoleMagicsForStar(content, role, star);
        REQUIRE(magics.size() == 1);
        CHECK(magics.front().first->ID == 5);
        CHECK(magics.front().second == 800);
    }
}

TEST_CASE("immutable content carries the exact game version", "[chess][content][version]")
{
    const ChessGameContent content(syntheticContentData(Difficulty::Normal), "1.2.3");
    CHECK(content.gameVersion() == "1.2.3");
}

TEST_CASE("conduction configuration participates in the content fingerprint", "[chess][content][conduction]")
{
    const ChessGameContent original(syntheticContentData(Difficulty::Normal));
    for (int field = 0; field < 3; ++field)
    {
        auto data = syntheticContentData(Difficulty::Normal);
        auto& chain = data.attackTags.chain;
        if (field == 0) ++chain.normalBounces;
        if (field == 1) ++chain.bounceRangeUnits;
        if (field == 2) ++chain.normalFalloffPct;
        CHECK(ChessGameContent(std::move(data)).contentFingerprint() != original.contentFingerprint());
    }
}

TEST_CASE("attack tag tuning participates in the content fingerprint", "[chess][content][fingerprint]")
{
    auto data = syntheticContentData(Difficulty::Normal);
    data.attackTags.ring.travelDecayPct = 80;
    const ChessGameContent original(data);
    data.attackTags.ring.travelDecayPct = 50;
    CHECK(ChessGameContent(std::move(data)).contentFingerprint() != original.contentFingerprint());
}

TEST_CASE("content fingerprint follows semantic rules but not the release label", "[chess][content][fingerprint]")
{
    auto changedData = syntheticContentData(Difficulty::Normal);
    changedData.balance.initialMoney++;
    auto renamedEffectData = syntheticContentData(Difficulty::Normal);
    renamedEffectData.magicEffects.front().name = "另一個顯示名稱";
    renamedEffectData.magicEffects.front().purpose = "另一段作者備註";
    auto changedEffectData = syntheticContentData(Difficulty::Normal);
    auto& changedModifier = std::get<ModifyAttributeAction>(
        changedEffectData.magicEffects.front().rules.front().actions.front());
    changedModifier.amount.flat++;
    const ChessGameContent first(syntheticContentData(Difficulty::Normal), "1.2.3");
    const ChessGameContent relabeled(syntheticContentData(Difficulty::Normal), "2.0.0");
    const ChessGameContent changed(std::move(changedData), "1.2.3");
    const ChessGameContent renamedEffect(std::move(renamedEffectData), "1.2.3");
    const ChessGameContent changedEffect(std::move(changedEffectData), "1.2.3");
    CHECK(first.contentFingerprint() == relabeled.contentFingerprint());
    CHECK(first.contentFingerprint() == renamedEffect.contentFingerprint());
    CHECK(first.contentFingerprint() != changed.contentFingerprint());
    CHECK(first.contentFingerprint() != changedEffect.contentFingerprint());
}

TEST_CASE("game version loader reads release configuration", "[chess][content][version]")
{
    TemporaryConfigDirectory files;
    files.write(
        "config/release.ini",
        "[其他]\n"
        "version=ignored\n"
        "  [ release\t] \r\n"
        "\tversion \t= 1.2.3 \r\n");

    CHECK(loadGameVersion(files.path()) == "1.2.3");
}

TEST_CASE("challenge NPC roles use configured stats and a single skill at every star", "[chess][content][npc]")
{
    TemporaryConfigDirectory files;
    auto data = syntheticContentData(Difficulty::Normal);
    data.roles.at(10).HeadID = 73;
    data.roles.at(10).FighterID = 151;
    const auto path = files.write("challenge.yaml", R"(NPC角色:
  - 角色ID: 60
    名稱: 測試劍魔
    稱號: 測試稱號
    外觀角色ID: 10
    費用: 5
    生命: 777
    內力: 100
    內力性質: 1
    攻擊: 150
    防禦: 120
    輕功: 95
    御劍: 80
    武功: 5
    威力: 900
遠征挑戰: []
)");
    ChessDiagnosticCollector diagnostics;
    REQUIRE(loadChessNpcRoles(path, data,
        [](std::string_view text) { return std::string(text); }, diagnostics.sink()));
    CHECK_FALSE(diagnostics.hasErrors());
    const ChessGameContent content(std::move(data));
    const auto* role = content.role(60);
    REQUIRE(role);
    CHECK(role->HeadID == 73);
    CHECK(role->FighterID == 151);
    CHECK(role->MaxHP == 777);
    CHECK(role->Cost == 5);
    CHECK(role->Attack == 150);
    CHECK(role->Defence == 120);
    CHECK(role->Speed == 95);
    CHECK_FALSE(std::ranges::contains(content.poolRoleIds(), role->ID));
    for (int star = 1; star <= 3; ++star)
    {
        const auto magics = chessRoleMagicsForStar(content, *role, star);
        REQUIRE(magics.size() == 1);
        CHECK(magics.front().first->ID == 5);
        CHECK(magics.front().second == 900);
    }

    auto invalid = loadYamlFile(path);
    auto invalidData = syntheticContentData(Difficulty::Normal);
    SECTION("cannot join a recruitable pool") { invalidData.poolRoleIds.push_back(60); }
    SECTION("unknown appearance") { invalid["NPC角色"][0]["外觀角色ID"] = 999; }
    SECTION("unknown martial art") { invalid["NPC角色"][0]["武功"] = 999; }
    SECTION("duplicate role") { invalid["NPC角色"].push_back(YAML::Clone(invalid["NPC角色"][0])); }
    SECTION("invalid tier") { invalid["NPC角色"][0]["費用"] = 6; }
    const auto invalidPath = files.write("invalid.yaml", YAML::Dump(invalid));
    CHECK_FALSE(loadChessNpcRoles(invalidPath, invalidData,
        [](std::string_view text) { return std::string(text); }, diagnostics.sink()));
    CHECK(diagnostics.hasErrors());
}

TEST_CASE("hidden combo keeps both shield resources and activates effects on normal attacks and ultimates", "[chess][content][combo][npc]")
{
    TemporaryConfigDirectory files;
    const auto path = files.write("combos.yaml", R"(羈絆:
  - 名稱: 隱藏測試
    羈絆ID: 0
    圖示: 9
    NPC專用: true
    成員: [20]
    閾值:
      - 人數: 1
        名稱: 測試門檻
        效果:
          - 類型: 開場狀態護盾
            護盾點數: 78
          - 類型: 開場控制護盾
            護盾點數: 102
          - 類型: 貫穿清除敵彈
            清除半徑百分比: 250
          - 類型: 出招疊加增傷減傷
            每次層數: 1
            層數上限: 4
            每層增傷百分比: 7
            每層承傷百分比: -3
)");
    ChessDiagnosticCollector diagnostics;
    auto combos = loadChessCombos(path,
        [](std::string_view text) { return std::string(text); }, diagnostics.sink());
    REQUIRE(combos.size() == 1);
    CHECK(combos.front().iconId == 9);
    CHECK(combos.front().isNpcOnly);
    const auto& threshold = combos.front().thresholds.front();
    CHECK(threshold.effects.size() == 4);
    REQUIRE(threshold.rules.size() == 4);
    const auto dispatch = [&](bool ultimate)
    {
        const EffectSourceBinding binding{
            .kind = EffectSourceKind::Combo, .sourceId = 0, .ownerUnitId = 1, .sourceTeam = 1};
        Battle::BattleRuntimeState runtime;
        runtime.effectRules.append(binding, threshold.rules);
        const std::vector<Battle::EffectUnitSnapshot> units{
            {.id = 1, .team = 1, .hp = 500, .maxHp = 500},
            {.id = 2, .team = 0, .hp = 500, .maxHp = 500}};
        const Battle::EffectEventData event{
            .event = EffectEvent::AttackCommitted,
            .header = {.binding = binding, .owner = &units.front(), .battle = Battle::BattleEffectReadView(units)},
            .payload = Battle::CastEventData{
                .provenance = {.sourceUnitId = 1, .magicId = 5, .ultimate = ultimate},
                .targetUnitId = 2}};
        return Battle::BattleEffectSystem{}.dispatch(runtime, event, runtime.random);
    };
    CHECK(dispatch(false).size() == 2);
    CHECK(dispatch(true).size() == 2);
    auto data = syntheticContentData(Difficulty::Normal);
    data.roles.at(20).MagicID[0] = 5;
    data.roles.at(20).MagicPower[0] = 100;
    data.combos = std::move(combos);
    const ChessGameContent content(std::move(data));
    PreparedChessBattle prepared;
    prepared.kind = PreparedChessBattleKind::Standalone;
    prepared.units = {{.unitId = 1, .roleId = 20, .team = 1, .tier = 2}};
    auto input = BattleSetupFactory::build(prepared, content, 100);
    auto creation = Battle::BattleRuntimeSession::createInitialized(std::move(input));
    const auto& runtime = creation.session.runtime().units.require(1);
    CHECK(runtime.status.statusShield == 78);
    CHECK(runtime.status.controlShield == 102);
    const auto analysis = analyzePreparedChessBattle(prepared, content, 100);
    REQUIRE(analysis.enemySynergies.size() == 1);
    CHECK(analysis.enemySynergies.front().name == "隱藏測試");
    CHECK(analysis.enemySynergies.front().active);
}

TEST_CASE("combo configuration requires explicit nonnegative icon IDs", "[chess][content][combo][config]")
{
    TemporaryConfigDirectory files;
    auto document = YAML::Load(R"(羈絆:
  - 名稱: 圖示測試
    羈絆ID: 74
    圖示: 17
    成員: [20]
    閾值:
      - 人數: 1
        名稱: 測試門檻
        效果: []
)");
    bool valid{};
    int expected{};
    auto combo = document["羈絆"][0];
    SECTION("configured ID is independent of combo position") { valid = true; expected = 17; }
    SECTION("zero is a valid asset ID") { combo["圖示"] = 0; valid = true; }
    SECTION("missing ID") { combo.remove("羈絆ID"); }
    SECTION("negative ID") { combo["羈絆ID"] = -1; }
    SECTION("duplicate ID") { document["羈絆"].push_back(YAML::Clone(combo)); }
    SECTION("missing icon") { combo.remove("圖示"); }
    SECTION("negative icon") { combo["圖示"] = -1; }
    SECTION("text icon") { combo["圖示"] = "蓮花"; }
    SECTION("fractional icon") { combo["圖示"] = 1.5; }
    SECTION("null icon") { combo["圖示"] = YAML::Null; }
    SECTION("list icon") { combo["圖示"] = YAML::Load("[1, 2]"); }
    const auto path = files.write("icons.yaml", YAML::Dump(document));
    ChessDiagnosticCollector diagnostics;
    const auto combos = loadChessCombos(path,
        [](std::string_view text) { return std::string(text); }, diagnostics.sink());
    CHECK(diagnostics.hasErrors() == !valid);
    if (valid)
    {
        REQUIRE(combos.size() == 1);
        CHECK(combos.front().id == 74);
        CHECK(combos.front().iconId == expected);
    }
    else CHECK(combos.empty());
}

TEST_CASE("0.2.22 only accepts 0.2.21 as an older compatible release", "[chess][content][version]")
{
    CHECK(chessGameVersionsCompatible("0.2.21", "0.2.22"));
    CHECK_FALSE(chessGameVersionsCompatible("0.2.22", "0.2.21"));
    for (const auto* version : {"0.2.17", "0.2.18", "0.2.19", "0.2.20"})
        CHECK_FALSE(chessGameVersionsCompatible(version, "0.2.22"));
    CHECK_FALSE(chessGameVersionsCompatible("0.2.17", "0.2.18"));
    CHECK_FALSE(chessGameVersionsCompatible("0.2.19", "0.2.20"));
    CHECK_FALSE(chessGameVersionsCompatible("0.2.21", "0.2.23"));
}

TEST_CASE("cosmetic icons do not change the gameplay content fingerprint", "[chess][content][combo][fingerprint]")
{
    auto data = syntheticContentData(Difficulty::Normal);
    data.neigong.push_back({.magicId = 5, .itemId = 9, .tier = 1, .name = "測試內功"});
    const ChessGameContent ordinary(data);
    SECTION("combo") { data.combos.front().iconId = 37; }
    SECTION("technique") { data.magics.at(5).IconID = 418; }
    SECTION("inventory") { data.items.at(9).iconId = 613; }
    SECTION("internal skill") { data.neigong.front().iconId = 418; }
    CHECK(ordinary.contentFingerprint() == ChessGameContent(std::move(data)).contentFingerprint());
}

TEST_CASE("NPC visibility participates in the immutable content fingerprint", "[chess][content][npc][fingerprint]")
{
    auto comboData = syntheticContentData(Difficulty::Normal);
    comboData.combos.front().isNpcOnly = true;
    const ChessGameContent ordinary(syntheticContentData(Difficulty::Normal));
    CHECK(ordinary.contentFingerprint() != ChessGameContent(std::move(comboData)).contentFingerprint());
}

TEST_CASE("game version loader uses development version when release configuration is absent", "[chess][content][version]")
{
    TemporaryConfigDirectory files;
    CHECK(loadGameVersion(files.path()) == "dev");
}

TEST_CASE("Chinese conversion requires every dictionary and chooses the longest match", "[chess][content]")
{
    TemporaryConfigDirectory files;
    const auto phrases = pathToUtf8(files.write("phrases.txt", "头发\t頭髮\r\n"));
    const auto characters = pathToUtf8(files.write("chars.txt", "头\t頭\n发\t發 髮\n"));
    const auto invalid = pathToUtf8(files.write("empty.txt", "# no translations\n"));
    ChineseConverter converter;
    CHECK_FALSE(converter.init({phrases, invalid}));
    CHECK_FALSE(converter.init({characters, pathToUtf8(files.path() / "missing.txt")}));
    CHECK(converter.convert("头发") == "头发");
    REQUIRE(converter.init({phrases, characters}));
    CHECK(converter.convert("头发发") == "頭髮發");
    const auto overrideFile = pathToUtf8(files.write("override.txt", "发\t髮 發"));
    REQUIRE(converter.init({phrases, characters, overrideFile}));
    CHECK(converter.convert("😀头发发ABC") == "😀頭髮髮ABC");
    CHECK_FALSE(converter.init({characters, invalid}));
    CHECK(converter.convert("发") == "髮");
}

TEST_CASE("content roots discover repository and packaged layouts from the executable", "[chess][content][path]")
{
    TemporaryConfigDirectory files;
    files.write("repository/work/game-dev/cc/STPhrases.txt", "");
    files.write("repository/config/chess_challenge.yaml", "");
    files.write("repository/config/chess_roles.yaml", "角色列表: []\n");
    files.write("repository/config/chess_magics.yaml", "武功列表: []\n");
    files.write("repository/config/chess_items.yaml", "物品列表: []\n");
    const auto repositoryExecutable = files.write("repository/x64/Release/kys_chess_cli.exe", "");

    const auto repositoryRoots = discoverChessContentRoots(repositoryExecutable);
    CHECK(repositoryRoots.dataRoot == std::filesystem::weakly_canonical(
        files.path() / "repository/work/game-dev"));
    CHECK(repositoryRoots.configRoot == std::filesystem::weakly_canonical(
        files.path() / "repository/config"));

    files.write("repository/.git", "gitdir: ../fake\n");
    files.write("repository/build/content/game/cc/STPhrases.txt", "");
    files.write("repository/build/content/game/config/chess_challenge.yaml", "stale");
    const auto stagedRoots = discoverChessContentRoots(repositoryExecutable);
    CHECK(stagedRoots.dataRoot == std::filesystem::weakly_canonical(
        files.path() / "repository/build/content/game"));
    CHECK(stagedRoots.configRoot == repositoryRoots.configRoot);

    files.write("package/build/content/game/config/chess_challenge.yaml", "");
    const auto isolated = chessContentRootsForDataRoot(files.path() / "package/build/content/game");
    CHECK(isolated.configRoot == isolated.dataRoot / "config");
    files.write("package/game/cc/STPhrases.txt", "");
    files.write("package/game/config/chess_challenge.yaml", "");
    files.write("package/game/config/chess_roles.yaml", "角色列表: []\n");
    files.write("package/game/config/chess_magics.yaml", "武功列表: []\n");
    files.write("package/game/config/chess_items.yaml", "物品列表: []\n");
    files.write("config/chess_challenge.yaml", "");
    const auto packagedExecutable = files.write("package/bin/kys_chess_cli.exe", "");

    const auto packagedRoots = discoverChessContentRoots(packagedExecutable);
    CHECK(packagedRoots.dataRoot == std::filesystem::weakly_canonical(
        files.path() / "package/game"));
    CHECK(packagedRoots.configRoot == std::filesystem::weakly_canonical(
        files.path() / "package/game/config"));

    // Verify checkout .git boundary stops ancestor search from climbing into a parent repo.
    files.write("repository/nested/.git", "gitdir: ../fake\n");
    const auto nestedExecutable = files.write("repository/nested/x64/Release/kys_chess_cli.exe", "");
    const auto nestedRoots = discoverChessContentRoots(nestedExecutable);
    CHECK(nestedRoots.dataRoot != repositoryRoots.dataRoot);
    CHECK(nestedRoots.dataRoot != stagedRoots.dataRoot);
}

TEST_CASE("battle YAML binds ordered formation slots to validated terrain", "[chess][content][map]")
{
    TemporaryConfigDirectory files;
    std::string ground;
    std::string buildings;
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            ground += x == 5 && y == 8 ? "179 " : "35 ";
            buildings += x == 3 && y == 7 ? "1430 " : "0 ";
        }
        ground += '\n';
        buildings += '\n';
    }
    auto maps = YAML::Load(R"(
戰場列表:
  - 戰場ID: 700
    名稱: 測試陣形
    地形ID: 4
    音樂ID: 7
    輪替: true
    我方站位: [[32, 21], [30, 23], [28, 21], [26, 21], [24, 21], [22, 21], [20, 21], [18, 21], [16, 21], [14, 21], [12, 21]]
    敵方站位: [[21, 30], [23, 30], [25, 30], [27, 30], [29, 30], [31, 30], [33, 30], [35, 30], [37, 30], [39, 30], [41, 30], [43, 30]]
    我方分身: [[34, 21]]
)");
    auto map = maps["戰場列表"][0];
    ChessGameContentData data;
    data.balance.challenges.emplace_back().enemies.resize(12);
    bool valid = false;
    SECTION("tile IDs use row-major order and slot counts determine capacity") { valid = true; }
    SECTION("missing final ally slot") { map["我方站位"].remove(10); }
    SECTION("standalone map too small for a full formation")
    {
        map["輪替"] = false;
        data.balance.challenges.clear();
        map["敵方站位"].remove(11);
        map["敵方站位"].remove(10);
    }
    SECTION("missing challenge reserve") { map["敵方站位"].remove(11); }
    SECTION("campaign requires more enemies than challenges") { data.balance.enemyTable.emplace_back().resize(13); }
    SECTION("missing row") { ground.erase(0, ground.find('\n') + 1); }
    SECTION("short row") { buildings.erase(0, 2); }
    SECTION("long row") { ground.insert(0, "1 "); }
    SECTION("invalid tile ID") { ground.replace(0, 2, "16384"); }
    SECTION("unknown terrain") { map["地形ID"] = 90; }
    SECTION("duplicate map") { maps["戰場列表"].push_back(YAML::Clone(map)); }
    SECTION("invalid rotation flag") { map["輪替"] = "typo"; }
    SECTION("outside terrain") { map["我方站位"][0][0] = 64; }
    SECTION("clone on fighter") { map["敵方分身"] = YAML::Load("[[30, 23]]"); }
    SECTION("clone in water") { map["我方分身"] = YAML::Load("[[5, 8]]"); }
    SECTION("standalone enemy isolated beyond a water barrier")
    {
        map["輪替"] = false;
        std::string river;
        for (int x = 0; x < 64; ++x) river += "179 ";
        std::size_t row = 0;
        for (int y = 0; y < 25; ++y) row = ground.find('\n', row) + 1;
        ground.replace(row, ground.find('\n', row) - row, river);
    }
    YAML::Node fields;
    auto field = fields["地形列表"][0];
    field["地形ID"] = 4;
    field["地面"] = ground;
    field["建築"] = buildings;
    files.write("chess_battlefields.yaml", YAML::Dump(fields));
    files.write("chess_battle_maps.yaml", YAML::Dump(maps));
    ChessDiagnosticCollector diagnostics;
    REQUIRE(ChessBattleMapCatalog::load(files.path(), data, diagnostics.sink()) == valid);
    if (!valid)
    {
        REQUIRE_FALSE(diagnostics.diagnostics().empty());
        CHECK(diagnostics.diagnostics().front().message.contains("chess_battle"));
        return;
    }
    const auto& layers = data.battlefields.at(4).layers;
    CHECK(layers[8 * 64 + 5] == 179 * 2);
    CHECK(layers[64 * 64 + 7 * 64 + 3] == 1430 * 2);
    const auto& loaded = data.battleMaps.at(700);
    REQUIRE(loaded.teammatePositions.size() == kChessFormationSlotCount);
    CHECK(loaded.teammatePositions[0] == ChessBattleMapPosition{32, 21});
    CHECK(loaded.teammatePositions[1] == ChessBattleMapPosition{30, 23});
    CHECK(loaded.teammatePositions.back() == ChessBattleMapPosition{12, 21});
    CHECK(loaded.enemyClonePositions.empty());
    const ChessGameContent content(std::move(data));
    CHECK(BattleSetupFactory::mapCanFit(content, 700, 11, 12));
    CHECK_FALSE(BattleSetupFactory::mapCanFit(content, 700, 12, 12));
    CHECK_FALSE(BattleSetupFactory::mapCanFit(content, 700, 11, 13));
    CHECK(std::ranges::contains(content.battleMapRotation(), 700));
}

namespace
{

void appendLe16(std::vector<std::uint8_t>& out, std::uint16_t value)
{
    out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
}

void appendLe32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFFu));
}

std::vector<std::uint8_t> compressKmapPayload(
    const std::vector<std::uint8_t>& payload,
    std::uint32_t version = 1)
{
    uLongf bound = compressBound(static_cast<uLong>(payload.size()));
    std::vector<std::uint8_t> compressed(bound);
    const int status = compress2(
        compressed.data(),
        &bound,
        payload.data(),
        static_cast<uLong>(payload.size()),
        Z_BEST_COMPRESSION);
    REQUIRE(status == Z_OK);
    compressed.resize(bound);

    std::vector<std::uint8_t> blob;
    blob.insert(blob.end(), {'K', 'M', 'A', 'P'});
    appendLe32(blob, version);
    appendLe32(blob, static_cast<std::uint32_t>(payload.size()));
    appendLe32(blob, static_cast<std::uint32_t>(compressed.size()));
    blob.insert(blob.end(), compressed.begin(), compressed.end());
    return blob;
}

std::vector<std::uint8_t> buildSyntheticBattleMapPayload(
    std::uint16_t gridSize = 64,
    std::int32_t fieldId = 4,
    std::int32_t battleId = 700,
    std::int32_t musicId = 7,
    std::uint8_t flags = 1,
    std::string_view name = "測試陣形",
    std::int16_t overrideFirstTile = 35 * 2)
{
    std::vector<std::uint8_t> payload;
    appendLe16(payload, gridSize);
    appendLe32(payload, 1);
    appendLe32(payload, 1);

    appendLe32(payload, static_cast<std::uint32_t>(fieldId));
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            std::int16_t tile = (x == 5 && y == 8) ? static_cast<std::int16_t>(179 * 2)
                : static_cast<std::int16_t>(35 * 2);
            if (x == 0 && y == 0) tile = overrideFirstTile;
            appendLe16(payload, static_cast<std::uint16_t>(tile));
        }
    }
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            const std::int16_t tile = (x == 3 && y == 7) ? static_cast<std::int16_t>(1430 * 2) : 0;
            appendLe16(payload, static_cast<std::uint16_t>(tile));
        }
    }

    appendLe32(payload, static_cast<std::uint32_t>(battleId));
    appendLe32(payload, static_cast<std::uint32_t>(fieldId));
    appendLe32(payload, static_cast<std::uint32_t>(musicId));
    payload.push_back(flags);
    appendLe16(payload, static_cast<std::uint16_t>(name.size()));
    payload.insert(payload.end(), name.begin(), name.end());

    const auto appendPositions = [&](std::initializer_list<ChessBattleMapPosition> positions) {
        appendLe16(payload, static_cast<std::uint16_t>(positions.size()));
        for (const auto& pos : positions)
        {
            payload.push_back(static_cast<std::uint8_t>(pos.x));
            payload.push_back(static_cast<std::uint8_t>(pos.y));
        }
    };
    appendPositions({{32, 21}, {30, 23}, {28, 21}, {26, 21}, {24, 21}, {22, 21}, {20, 21}, {18, 21}, {16, 21}, {14, 21}, {12, 21}});
    appendPositions({{21, 30}, {23, 30}, {25, 30}, {27, 30}, {29, 30}, {31, 30}, {33, 30}, {35, 30}, {37, 30}, {39, 30}, {41, 30}, {43, 30}});
    appendPositions({{34, 21}});
    appendPositions({});
    return payload;
}

void writeBinaryFile(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

}

TEST_CASE("compact binary battle map catalog matches YAML parity and content fingerprint", "[chess][content][map]")
{
    TemporaryConfigDirectory yamlDir;
    TemporaryConfigDirectory binDir;
    std::string ground;
    std::string buildings;
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            ground += x == 5 && y == 8 ? "179 " : "35 ";
            buildings += x == 3 && y == 7 ? "1430 " : "0 ";
        }
        ground += '\n';
        buildings += '\n';
    }
    YAML::Node fields;
    auto field = fields["地形列表"][0];
    field["地形ID"] = 4;
    field["地面"] = ground;
    field["建築"] = buildings;
    yamlDir.write("chess_battlefields.yaml", YAML::Dump(fields));
    yamlDir.write("chess_battle_maps.yaml", R"(
戰場列表:
  - 戰場ID: 700
    名稱: 測試陣形
    地形ID: 4
    音樂ID: 7
    輪替: true
    我方站位: [[32, 21], [30, 23], [28, 21], [26, 21], [24, 21], [22, 21], [20, 21], [18, 21], [16, 21], [14, 21], [12, 21]]
    敵方站位: [[21, 30], [23, 30], [25, 30], [27, 30], [29, 30], [31, 30], [33, 30], [35, 30], [37, 30], [39, 30], [41, 30], [43, 30]]
    我方分身: [[34, 21]]
)");

    writeBinaryFile(binDir.path() / "chess_maps.bin", compressKmapPayload(buildSyntheticBattleMapPayload()));

    auto yamlData = syntheticContentData(Difficulty::Normal);
    auto binData = syntheticContentData(Difficulty::Normal);
    yamlData.balance.challenges.emplace_back().enemies.resize(12);
    binData.balance.challenges.emplace_back().enemies.resize(12);

    ChessDiagnosticCollector yamlDiagnostics;
    ChessDiagnosticCollector binDiagnostics;
    REQUIRE(ChessBattleMapCatalog::load(yamlDir.path(), yamlData, yamlDiagnostics.sink()));
    REQUIRE(ChessBattleMapCatalog::load(binDir.path(), binData, binDiagnostics.sink()));
    CHECK_FALSE(yamlDiagnostics.hasErrors());
    CHECK_FALSE(binDiagnostics.hasErrors());

    REQUIRE(binData.battlefields.size() == yamlData.battlefields.size());
    for (const auto& [id, yamlField] : yamlData.battlefields)
    {
        REQUIRE(binData.battlefields.contains(id));
        CHECK(binData.battlefields.at(id).layers == yamlField.layers);
    }
    REQUIRE(binData.battleMaps.size() == yamlData.battleMaps.size());
    for (const auto& [id, yamlMap] : yamlData.battleMaps)
    {
        REQUIRE(binData.battleMaps.contains(id));
        const auto& binMap = binData.battleMaps.at(id);
        CHECK(binMap.battlefieldId == yamlMap.battlefieldId);
        CHECK(binMap.musicId == yamlMap.musicId);
        CHECK(binMap.name == yamlMap.name);
        CHECK(binMap.inRotation == yamlMap.inRotation);
        CHECK(binMap.teammatePositions == yamlMap.teammatePositions);
        CHECK(binMap.enemyPositions == yamlMap.enemyPositions);
        CHECK(binMap.allyClonePositions == yamlMap.allyClonePositions);
        CHECK(binMap.enemyClonePositions == yamlMap.enemyClonePositions);
    }

    const ChessGameContent yamlContent(std::move(yamlData));
    const ChessGameContent binContent(std::move(binData));
    CHECK(binContent.contentFingerprint() == yamlContent.contentFingerprint());
    CHECK(binContent.battleMapRotation() == yamlContent.battleMapRotation());
}

TEST_CASE("compact binary battle map catalog rejects malformed inputs without silent fallback", "[chess][content][map]")
{
    TemporaryConfigDirectory files;
    ChessGameContentData data;
    data.balance.challenges.emplace_back().enemies.resize(12);
    ChessDiagnosticCollector diagnostics;

    const auto binPath = files.path() / "chess_maps.bin";
    SECTION("missing catalog") {}
    SECTION("truncated header") { writeBinaryFile(binPath, {'K', 'M', 'A', 'P', 1}); }
    SECTION("bad magic")
    {
        auto blob = compressKmapPayload(buildSyntheticBattleMapPayload());
        blob[0] = 'X';
        writeBinaryFile(binPath, blob);
    }
    SECTION("unsupported version")
    {
        writeBinaryFile(binPath, compressKmapPayload(buildSyntheticBattleMapPayload(), 2));
    }
    SECTION("trailing compressed bytes")
    {
        auto blob = compressKmapPayload(buildSyntheticBattleMapPayload());
        blob.push_back(0);
        writeBinaryFile(binPath, blob);
    }
    SECTION("corrupt compressed stream")
    {
        auto blob = compressKmapPayload(buildSyntheticBattleMapPayload());
        blob.back() ^= 0xFFu;
        writeBinaryFile(binPath, blob);
    }
    SECTION("wrong grid size")
    {
        writeBinaryFile(binPath, compressKmapPayload(buildSyntheticBattleMapPayload(32)));
    }
    SECTION("invalid odd tile value")
    {
        writeBinaryFile(binPath, compressKmapPayload(buildSyntheticBattleMapPayload(64, 4, 700, 7, 1, "測試", 3)));
    }
    SECTION("reserved riverside battlefield id")
    {
        writeBinaryFile(binPath, compressKmapPayload(buildSyntheticBattleMapPayload(64, ChessRiversideMap::BattlefieldId)));
    }
    SECTION("unknown flag bits")
    {
        writeBinaryFile(binPath, compressKmapPayload(buildSyntheticBattleMapPayload(64, 4, 700, 7, 0x02)));
    }
    SECTION("trailing uncompressed payload bytes")
    {
        auto payload = buildSyntheticBattleMapPayload();
        payload.push_back(0x42);
        writeBinaryFile(binPath, compressKmapPayload(payload));
    }

    CHECK_FALSE(ChessBattleMapCatalog::load(files.path(), data, diagnostics.sink()));
    REQUIRE_FALSE(diagnostics.diagnostics().empty());
    CHECK(diagnostics.diagnostics().front().message.contains("chess_maps.bin"));
}

TEST_CASE("compact binary battle map catalog avoids stale data when YAML sources are newer", "[chess][content][map]")
{
    TemporaryConfigDirectory files;
    std::string ground;
    std::string buildings;
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            ground += "35 ";
            buildings += "0 ";
        }
        ground += '\n';
        buildings += '\n';
    }
    YAML::Node fields;
    auto field = fields["地形列表"][0];
    field["地形ID"] = 4;
    field["地面"] = ground;
    field["建築"] = buildings;
    const auto fieldsPath = files.write("chess_battlefields.yaml", YAML::Dump(fields));
    const auto mapsPath = files.write("chess_battle_maps.yaml", R"(
戰場列表:
  - 戰場ID: 700
    名稱: 來源新版
    地形ID: 4
    音樂ID: 19
    輪替: true
    我方站位: [[32, 21], [30, 23], [28, 21], [26, 21], [24, 21], [22, 21], [20, 21], [18, 21], [16, 21], [14, 21], [12, 21]]
    敵方站位: [[21, 30], [23, 30], [25, 30], [27, 30], [29, 30], [31, 30], [33, 30], [35, 30], [37, 30], [39, 30], [41, 30], [43, 30]]
)");
    const auto binPath = files.path() / "chess_maps.bin";
    writeBinaryFile(binPath, compressKmapPayload(buildSyntheticBattleMapPayload(64, 4, 700, 7, 1, "編譯快取")));

    const auto baseTime = std::filesystem::last_write_time(mapsPath);
    std::filesystem::last_write_time(fieldsPath, baseTime);
    std::filesystem::last_write_time(binPath, baseTime + std::chrono::seconds(10));

    {
        ChessGameContentData data;
        data.balance.challenges.emplace_back().enemies.resize(12);
        ChessDiagnosticCollector diagnostics;
        REQUIRE(ChessBattleMapCatalog::load(files.path(), data, diagnostics.sink()));
        CHECK(data.battleMaps.at(700).name == "編譯快取");
        CHECK(data.battleMaps.at(700).musicId == 7);
    }

    // Corrupting an up-to-date binary must fail rather than falling back to YAML.
    {
        writeBinaryFile(binPath, {'B', 'A', 'D', '!'});
        std::filesystem::last_write_time(binPath, baseTime + std::chrono::seconds(10));
        ChessGameContentData data;
        data.balance.challenges.emplace_back().enemies.resize(12);
        ChessDiagnosticCollector diagnostics;
        CHECK_FALSE(ChessBattleMapCatalog::load(files.path(), data, diagnostics.sink()));
        REQUIRE_FALSE(diagnostics.diagnostics().empty());
        CHECK(diagnostics.diagnostics().front().message.contains("chess_maps.bin"));
    }

    // Editing YAML after the binary was generated must bypass the stale binary.
    {
        writeBinaryFile(binPath, compressKmapPayload(buildSyntheticBattleMapPayload(64, 4, 700, 7, 1, "編譯快取")));
        std::filesystem::last_write_time(binPath, baseTime);
        std::filesystem::last_write_time(mapsPath, baseTime + std::chrono::seconds(20));
        ChessGameContentData data;
        data.balance.challenges.emplace_back().enemies.resize(12);
        ChessDiagnosticCollector diagnostics;
        REQUIRE(ChessBattleMapCatalog::load(files.path(), data, diagnostics.sink()));
        CHECK(data.battleMaps.at(700).name == "來源新版");
        CHECK(data.battleMaps.at(700).musicId == 19);
    }
}

TEST_CASE("challenge configuration rejects duplicate challenge names", "[chess][content][config]")
{
    TemporaryConfigDirectory files;
    const auto balance = files.write("balance.yaml", "棋手天賦: {預設: 神兵, 可選: [神兵]}\n玩家裝備獎勵: {基本: [], 天賦額外: {}}\n");
    const auto challenges = files.write(
        "challenge.yaml",
        "遠征挑戰:\n"
        "  - 名稱: 重複名稱\n"
        "    敵人: []\n"
        "  - 名稱: 重複名稱\n"
        "    敵人: []\n");
    ChessDiagnosticCollector diagnostics;
    BalanceConfig result;

    CHECK_FALSE(loadBalanceConfig(
        balance,
        challenges,
        [](std::string_view text) { return std::string(text); },
        diagnostics.sink(),
        result));
    CHECK(diagnostics.hasErrors());
}

TEST_CASE("challenge configuration rejects duplicate reward meanings in one choice", "[chess][content][config]")
{
    TemporaryConfigDirectory files;
    const auto balance = files.write("balance.yaml", "棋手天賦: {預設: 神兵, 可選: [神兵]}\n玩家裝備獎勵: {基本: [], 天賦額外: {}}\n");
    const auto challenges = files.write(
        "challenge.yaml",
        "遠征挑戰:\n"
        "  - 名稱: 獎勵測試\n"
        "    敵人: []\n"
        "    獎勵:\n"
        "      - 類型: 獲取金幣\n"
        "        數值: 1\n"
        "      - 類型: 獲取金幣\n"
        "        數值: 1\n");
    ChessDiagnosticCollector diagnostics;
    BalanceConfig result;

    CHECK_FALSE(loadBalanceConfig(
        balance,
        challenges,
        [](std::string_view text) { return std::string(text); },
        diagnostics.sink(),
        result));
    CHECK(diagnostics.hasErrors());
}

TEST_CASE("challenge configuration reads Traditional Chinese star and equipment fields",
          "[chess][content][challenge]")
{
    TemporaryConfigDirectory files;
    const auto balance = files.write("balance.yaml", "棋手天賦: {預設: 神兵, 可選: [神兵]}\n玩家裝備獎勵: {基本: [], 天賦額外: {}}\n");
    const auto challenges = files.write(
        "challenge.yaml",
        "遠征挑戰:\n"
        "  - 名稱: 權威資料\n"
        "    敵人:\n"
        "      - 角色ID: 10\n"
        "        星級: 3\n"
        "        武器: 100\n"
        "        防具: 200\n"
        "    獎勵: []\n");
    ChessDiagnosticCollector diagnostics;
    BalanceConfig result;

    REQUIRE(loadBalanceConfig(
        balance,
        challenges,
        [](std::string_view text) { return std::string(text); },
        diagnostics.sink(),
        result));

    REQUIRE(result.challenges.size() == 1);
    REQUIRE(result.challenges.front().enemies.size() == 1);
    CHECK(result.challenges.front().enemies.front().star == 3);
    CHECK(result.challenges.front().enemies.front().weaponId == 100);
    CHECK(result.challenges.front().enemies.front().armorId == 200);
}

TEST_CASE("talent configuration reads the strengthening parameters for each pool", "[chess][content][talent][backbone]")
{
    TemporaryConfigDirectory files;
    const auto balance = files.write("balance.yaml", "棋手天賦: {預設: 中堅, 可選: [中堅, 入局]}\n玩家裝備獎勵: {基本: [], 天賦額外: {}}\n");
    const auto challenge = files.write("challenge.yaml", "遠征挑戰: []\n");
    ChessDiagnosticCollector diagnostics;
    BalanceConfig result;
    REQUIRE(loadBalanceConfig(balance, challenge,
        [](std::string_view text) { return std::string(text); }, diagnostics.sink(), result));

    CHECK(result.allowsTalent(ChessTalentId::Protagonist));
    CHECK(result.protagonist().protagonistRoleId == 432);
    CHECK(result.protagonist().disciplines == std::vector{82, 71});
    CHECK(result.protagonist().soloComboId == 90);
    CHECK(result.availableTalents == std::vector{ChessTalentId::Backbone, ChessTalentId::Protagonist});
    const auto& talent = result.talent(ChessTalentId::Backbone);
    CHECK(talent.targetTier == 3);
    CHECK(talent.backbonePowerOffsets.front().normalPowerOffset == 5);
    CHECK(talent.backbonePowerOffsets.back().normalPowerOffset == -5);
    CHECK(talent.backbonePowerOffsets.back().ultimatePowerOffset == -15);
    CHECK(talent.strengtheningChargesPerExtraStar == 2);
    CHECK(talent.strengtheningDamagePercent == 37);
    CHECK(talent.extraStarCap == 6);
    const auto& alliance = result.talent(ChessTalentId::Alliance);
    CHECK(alliance.selectedComboBonus == 1);
    CHECK(alliance.reducedThresholdMinimum == 7);
    CHECK(alliance.thresholdReduction == 2);
}

TEST_CASE("content validates the backbone stats derived from the active pool", "[chess][content][talent][backbone]")
{
    auto data = syntheticContentData(Difficulty::Hard);
    data.balance.availableTalents.push_back(ChessTalentId::Backbone);
    data.balance.talents.emplace(ChessTalentId::Backbone, ChessTalentDefinition{.targetTier = 3});
    data.poolRoleIds = {10, 20, 30, 40};
    data.roles.at(10).Cost = 5;
    data.roles.at(20).Cost = 3;
    data.roles.at(20).MaxHP = 200;
    auto& sourcePeer = data.roles[30];
    sourcePeer.ID = 30;
    sourcePeer.Cost = 5;
    sourcePeer.MaxHP = 400;
    sourcePeer.Attack = 30;
    auto& targetPeer = data.roles[40];
    targetPeer = data.roles.at(20);
    targetPeer.ID = 40;
    targetPeer.MaxHP = 201;
    auto& outsidePool = data.roles[50];
    outsidePool.ID = 50;
    outsidePool.Cost = 5;
    outsidePool.MaxHP = 1600;
    outsidePool.Attack = 200;
    std::string_view diagnosticText;
    SECTION("negative life")
    {
        sourcePeer.MaxHP = 1206;
        diagnosticText = "生命 -1";
    }
    SECTION("life rounds to zero after using both fractional medians")
    {
        sourcePeer.MaxHP = 1201;
        diagnosticText = "生命 0";
    }
    SECTION("negative attack despite positive life")
    {
        sourcePeer.Attack = 194;
        diagnosticText = "攻擊 -1";
    }
    SECTION("roles outside the pool do not affect the medians")
    {
        sourcePeer.MaxHP = 1199;
    }
    SECTION("a pool with candidates needs a target tier")
    {
        data.poolRoleIds = {10, 30};
        diagnosticText = "棋池缺少3費棋子";
    }

    const ChessGameContent content(std::move(data));
    ChessDiagnosticCollector diagnostics;
    CHECK(validateChessBackboneConversions(content, diagnostics.sink()) == diagnosticText.empty());
    if (diagnosticText.empty())
    {
        REQUIRE(content.backboneCombatBase(10));
        CHECK(content.backboneCombatBase(10)->hp == 1);
        CHECK_FALSE(content.backboneCombatBase(20));
        CHECK_FALSE(content.backboneCombatBase(50));
        CHECK_FALSE(diagnostics.hasErrors());
    }
    else
    {
        REQUIRE(diagnostics.diagnostics().size() == 1);
        CHECK(diagnostics.hasErrors());
        CHECK(diagnostics.diagnostics().front().message.contains(diagnosticText));
    }
}

TEST_CASE("pool configuration rejects duplicate role identifiers", "[chess][content][config]")
{
    TemporaryConfigDirectory files;
    const auto pool = files.write("pool.yaml", "角色: [10, 20, 10]\n");
    ChessDiagnosticCollector diagnostics;
    std::vector<int> roleIds;

    CHECK_FALSE(loadChessPoolRoleIds(pool, roleIds, diagnostics.sink()));
    CHECK(diagnostics.hasErrors());
}

TEST_CASE("late bloomer configuration loads training milestones and tier shields", "[chess][content][talent]")
{
    TemporaryConfigDirectory files;
    auto talents = YAML::Load(std::string(talentsFixtureText));
    talents["棋手天賦"]["晚成"]["突破勝場"] = 31;
    talents["棋手天賦"]["晚成"]["各費開場狀態護盾"] = YAML::Load("[801, 401, 201, 0, 0]");
    files.write("chess_talents.yaml", YAML::Dump(talents));
    const auto balance = files.write("balance.yaml", "棋手天賦: {預設: 晚成, 可選: [晚成]}\n玩家裝備獎勵: {基本: [], 天賦額外: {}}\n");
    const auto challenge = files.write("challenge.yaml", "遠征挑戰: []\n");
    ChessDiagnosticCollector diagnostics;
    BalanceConfig result;
    REQUIRE(loadBalanceConfig(balance, challenge,
        [](std::string_view text) { return std::string(text); }, diagnostics.sink(), result));
    CHECK(result.talent(ChessTalentId::LateBloomer).evolutionWins == 31);
    CHECK(result.talent(ChessTalentId::LateBloomer).evolutionStatusShields == std::array{801, 401, 201, 0, 0});
}

TEST_CASE("content lookups use stable numeric identifiers", "[chess][content]")
{
    const ChessGameContent content(syntheticContentData(Difficulty::Normal));

    REQUIRE(content.role(10));
    CHECK(content.role(10)->Cost == 1);
    CHECK(content.role(999) == nullptr);
    REQUIRE(content.magic(5));
    CHECK(content.magic(5)->Name == "測試武功");
    REQUIRE(content.item(9));
    CHECK(content.item(9)->name == "測試裝備");
}

TEST_CASE("internal skill configuration can override legacy names with Traditional Chinese",
          "[chess][content][neigong]")
{
    TemporaryConfigDirectory files;
    const auto config = files.write(
        "chess_neigong.yaml",
        "選擇數量: 1\n"
        "層級分配:\n"
        "  - 層級: 1\n"
        "    武功: [93]\n"
        "名稱:\n"
        "  93: 聖火神功\n"
        "效果:\n"
        "  93: []\n");
    ChessItemDefinition item;
    item.id = 1;
    item.itemType = 2;
    item.magicId = 93;
    ChessMagicDefinition magic;
    magic.ID = 93;
    magic.Name = "舊版名稱";
    magic.IconID = 418;
    const std::map<int, ChessItemDefinition> items{{item.id, item}};
    const std::map<int, ChessMagicDefinition> magics{{magic.ID, magic}};
    ChessDiagnosticCollector diagnostics;
    NeigongConfig resultConfig;
    std::vector<NeigongDef> pool;

    SECTION("a manual pointing to an unknown skill reports a content error")
    {
        CHECK_FALSE(loadChessNeigong(config, items, {}, diagnostics.sink(), resultConfig, pool));
        CHECK(diagnostics.hasErrors());
        CHECK(pool.empty());
    }
    SECTION("manual and painting retain their independent IDs")
    {
        REQUIRE(loadChessNeigong(config, items, magics, diagnostics.sink(), resultConfig, pool));
        REQUIRE(pool.size() == 1);
        CHECK(pool.front().name == "聖火神功");
        CHECK(pool.front().itemId == 1);
        CHECK(pool.front().iconId == 418);
    }
    SECTION("a new internal skill can be offered without an inventory manual")
    {
        REQUIRE(loadChessNeigong(config, {}, magics, diagnostics.sink(), resultConfig, pool));
        REQUIRE(pool.size() == 1);
        CHECK(pool.front().magicId == 93);
        CHECK(pool.front().itemId == -1);
        CHECK(pool.front().iconId == 418);
    }
}

TEST_CASE("diagnostics are collected without writing protocol output", "[chess][content]")
{
    ChessDiagnosticCollector collector;
    const auto sink = collector.sink();
    emitChessDiagnostic(sink, ChessDiagnosticSeverity::Warning, "測試來源", "測試警告");
    emitChessDiagnostic(sink, ChessDiagnosticSeverity::Error, "測試來源", "測試錯誤");

    REQUIRE(collector.diagnostics().size() == 2);
    CHECK(collector.diagnostics()[0].source == "測試來源");
    CHECK(collector.hasErrors());
}

TEST_CASE("talent configuration rejects malformed identities ranges and legacy keys", "[chess][talent][content]")
{
    // 測試自有平衡樣本：欄位結構對齊正式設定，數值皆為本測試所有。
    constexpr std::string_view balanceFixture = R"(棋手天賦:
  預設: 神兵
  可選: [神兵]
玩家裝備獎勵:
  基本:
    - 關卡: 3
      最高層級: 2
      選項數量: 2
      追加選項費用: 4
      最低層級: 1
    - 關卡: 7
      最高層級: 3
      選項數量: 2
      追加選項費用: 4
      最低層級: 1
神兵商店:
  通關後: 5
  價格: 30
)";
    TemporaryConfigDirectory files;
    auto balance = YAML::Load(std::string(balanceFixture));
    auto talents = YAML::Load(std::string(talentsFixtureText));
    SECTION("unknown talent") { balance["棋手天賦"]["預設"] = "未知"; }
    SECTION("duplicate choice") { balance["棋手天賦"]["可選"].push_back("神兵"); }
    SECTION("removed CLI only key is rejected") { balance["棋手天賦"]["CLI限定"].push_back("入局"); }
    SECTION("empty choice") { balance["棋手天賦"]["可選"] = YAML::Node(YAML::NodeType::Sequence); }
    SECTION("default outside choices") { balance["棋手天賦"]["可選"] = YAML::Load("[晚成]"); }
    SECTION("missing catalog entry") { talents["棋手天賦"].remove("賭徒"); }
    SECTION("missing hero") { talents["棋手天賦"]["入局"].remove("角色ID"); }
    SECTION("invalid hero") { talents["棋手天賦"]["入局"]["角色ID"] = -1; }
    SECTION("empty disciplines") { talents["棋手天賦"]["入局"]["本門羈絆ID"] = YAML::Load("[]"); }
    SECTION("duplicate disciplines") { talents["棋手天賦"]["入局"]["本門羈絆ID"] = YAML::Load("[5, 5]"); }
    SECTION("solo also a discipline") { talents["棋手天賦"]["入局"]["原配絕招羈絆ID"] = 82; }
    SECTION("unknown catalog field") { talents["棋手天賦"]["神兵"]["未知"] = 1; }
    SECTION("unknown catalog root") { talents["未知"] = 1; }
    SECTION("evolution wins") { talents["棋手天賦"]["晚成"]["突破勝場"] = 0; }
    SECTION("evolution shields need five tiers") { talents["棋手天賦"]["晚成"]["各費開場狀態護盾"] = YAML::Load("[80, 40, 20]"); }
    SECTION("evolution shields cannot be negative") { talents["棋手天賦"]["晚成"]["各費開場狀態護盾"][0] = -1; }
    SECTION("negative synergy bonus") { talents["棋手天賦"]["合縱"]["開局羈絆加點"] = -1; }
    SECTION("synergy bonus cannot activate an empty pair") { talents["棋手天賦"]["合縱"]["開局羈絆加點"] = 2; }
    SECTION("invalid reduced threshold") { talents["棋手天賦"]["合縱"]["高階門檻"]["最低門檻"] = 1; }
    SECTION("reduction must leave a positive threshold") { talents["棋手天賦"]["合縱"]["高階門檻"]["降低人數"] = 7; }
    SECTION("stack cap") { talents["棋手天賦"]["賭徒"]["賭運"]["層數上限"] = 0; }
    SECTION("ban range") { talents["棋手天賦"]["賭徒"]["開局額外禁棋"]["最低費用"] = 3; }
    SECTION("zero guarantee count") { talents["棋手天賦"]["中堅"]["刷新保證"]["每次數量"] = 0; }
    SECTION("backbone destination other than three") { talents["棋手天賦"]["中堅"]["目標費用"] = 4; }
    SECTION("negative strengthening count") { talents["棋手天賦"]["中堅"]["額外星級加成"]["每顆強化次數"] = -1; }
    SECTION("missing strengthening count") { talents["棋手天賦"]["中堅"]["額外星級加成"].remove("每顆強化次數"); }
    SECTION("zero strengthening percentage") { talents["棋手天賦"]["中堅"]["額外星級加成"]["強化傷害百分比"] = 0; }
    SECTION("excessive strengthening percentage") { talents["棋手天賦"]["中堅"]["額外星級加成"]["強化傷害百分比"] = 101; }
    SECTION("equipment range") { balance["玩家裝備獎勵"]["基本"][0]["最低層級"] = 4; }
    SECTION("missing equipment minimum") { balance["玩家裝備獎勵"]["基本"][0].remove("最低層級"); }
    SECTION("duplicate reward round") { balance["玩家裝備獎勵"]["基本"][1]["關卡"] = 3; }
    SECTION("negative shop price") { balance["神兵商店"]["價格"] = -30; }
    SECTION("legacy simplified key") { balance["玩家装备奖励"] = balance["玩家裝備獎勵"]; balance.remove("玩家裝備獎勵"); }
    const auto path = files.write("chess_balance_hard.yaml", YAML::Dump(balance));
    files.write("chess_talents.yaml", YAML::Dump(talents));
    const auto challenge = files.write("chess_challenge.yaml", "遠征挑戰: []\n");
    BalanceConfig parsed;
    ChessDiagnosticCollector diagnostics;
    CHECK_FALSE(loadBalanceConfig(
        path,
        challenge,
        {},
        diagnostics.sink(),
        parsed));
}

TEST_CASE("Content fingerprint includes initialIntervalFrames and scheduledMpBarReleaseOnly",
          "[chess][content][fingerprint]")
{
    auto baseData = syntheticContentData(Difficulty::Normal);
    EffectRule rule{
        .id = EffectRuleId{ 1 },
        .event = EffectEvent::FrameAdvanced,
        .intervalFrames = 60,
        .initialIntervalFrames = 0,
        .scheduledMpBarReleaseOnly = false,
    };
    baseData.combos.front().thresholds.front().rules = { rule };
    const auto fpBase = ChessGameContent(baseData).contentFingerprint();

    auto withInitial = baseData;
    withInitial.combos.front().thresholds.front().rules.front().initialIntervalFrames = 1;
    const auto fpInitial = ChessGameContent(withInitial).contentFingerprint();
    CHECK(fpInitial != fpBase);

    auto withScheduled = baseData;
    withScheduled.combos.front().thresholds.front().rules.front().scheduledMpBarReleaseOnly = true;
    const auto fpScheduled = ChessGameContent(withScheduled).contentFingerprint();
    CHECK(fpScheduled != fpBase);
    CHECK(fpScheduled != fpInitial);
}

TEST_CASE("ChessContentLoader::loadBalance parses early choice config without full catalog", "[chess][content][balance]")
{
    TemporaryConfigDirectory files;
    files.write("chess_talents.yaml", talentsFixtureText);
    files.write("chess_challenge.yaml", "遠征挑戰: []\n");
    files.write(
        "chess_balance_easy.yaml",
        "棋手天賦:\n"
        "  預設: 神兵\n"
        "  可選: [神兵]\n"
        "玩家裝備獎勵:\n"
        "  基本: []\n"
        "  天賦額外: {}\n");
    files.write(
        "chess_balance_normal.yaml",
        "棋手天賦:\n"
        "  預設: 晚成\n"
        "  可選: [神兵, 晚成, 賭徒]\n"
        "玩家裝備獎勵:\n"
        "  基本: []\n"
        "  天賦額外: {}\n");

    ChessDiagnosticCollector diagnostics;
    ChessContentLoadOptions easyOptions;
    easyOptions.dataRoot = files.path();
    easyOptions.configRoot = files.path();
    easyOptions.difficulty = Difficulty::Easy;
    easyOptions.diagnostics = diagnostics.sink();

    const auto easyBalance = ChessContentLoader::loadBalance(easyOptions);
    REQUIRE(easyBalance);
    CHECK(easyBalance->defaultTalent == ChessTalentId::DivineArms);
    CHECK(easyBalance->availableTalents == std::vector{ ChessTalentId::DivineArms });

    ChessContentLoadOptions normalOptions = easyOptions;
    normalOptions.difficulty = Difficulty::Normal;
    const auto normalBalance = ChessContentLoader::loadBalance(normalOptions);
    REQUIRE(normalBalance);
    CHECK(normalBalance->defaultTalent == ChessTalentId::LateBloomer);
    CHECK(normalBalance->availableTalents == std::vector{
        ChessTalentId::DivineArms,
        ChessTalentId::LateBloomer,
        ChessTalentId::Gambler,
    });

    ChessContentLoadOptions missingHardOptions = easyOptions;
    missingHardOptions.difficulty = Difficulty::Hard;
    CHECK_FALSE(ChessContentLoader::loadBalance(missingHardOptions));
    REQUIRE(diagnostics.hasErrors());
    const auto& missing = diagnostics.diagnostics().back();
    CHECK(missing.source == "平衡配置");
    CHECK(missing.message.contains(pathToUtf8(std::filesystem::canonical(files.path()) / "chess_balance_hard.yaml")));
    CHECK(missing.message.contains("找不到檔案"));
    CHECK(missing.message.contains("完整解壓縮"));

    files.write("chess_talents.yaml", "broken: [");
    CHECK_FALSE(ChessContentLoader::loadBalance(easyOptions));
    const auto& malformed = diagnostics.diagnostics().back();
    CHECK(malformed.message.contains("chess_talents.yaml"));
    CHECK_FALSE(malformed.message.contains("找不到檔案"));
    CHECK(malformed.message.contains("line"));
}

TEST_CASE("ChessContentLoader file lists separate early choice files from full catalog and use chess_maps.bin",
          "[chess][content][prefetch]")
{
    const ChessContentRoots roots{
        .dataRoot = std::filesystem::path("/game"),
        .configRoot = std::filesystem::path("/game/config"),
    };
    const auto hasSuffix = [](const std::vector<std::string>& paths, std::string_view suffix) {
        return std::ranges::any_of(paths, [&](const std::string& p) {
            return p.ends_with(suffix);
        });
    };

    const auto easyBalanceFiles = ChessContentLoader::balanceConfigFiles(roots, Difficulty::Easy);
    CHECK(easyBalanceFiles.size() == 3);
    CHECK(hasSuffix(easyBalanceFiles, "chess_balance_easy.yaml"));
    CHECK(hasSuffix(easyBalanceFiles, "chess_talents.yaml"));
    CHECK(hasSuffix(easyBalanceFiles, "chess_challenge.yaml"));
    CHECK_FALSE(hasSuffix(easyBalanceFiles, "chess_roles.bin"));
    CHECK_FALSE(hasSuffix(easyBalanceFiles, "chess_maps.bin"));

    const auto commonFiles = ChessContentLoader::commonPrefetchFiles(roots);
    CHECK(hasSuffix(commonFiles, "chess_submaps.yaml"));
    CHECK(hasSuffix(commonFiles, "chess_maps.bin"));
    CHECK(hasSuffix(commonFiles, "STPhrases.txt"));
    CHECK(hasSuffix(commonFiles, "STCharacters.txt"));
    CHECK(hasSuffix(commonFiles, "chess_roles.bin"));
    CHECK_FALSE(hasSuffix(commonFiles, "chess_roles.yaml"));
    CHECK_FALSE(hasSuffix(commonFiles, "chess_battle_maps.yaml"));
    CHECK_FALSE(hasSuffix(commonFiles, "chess_battlefields.yaml"));

    const auto easyContentFiles = ChessContentLoader::contentFiles(roots, Difficulty::Easy);
    CHECK(hasSuffix(easyContentFiles, "chess_pool_easy.yaml"));
    CHECK(hasSuffix(easyContentFiles, "chess_balance_easy.yaml"));
    CHECK(hasSuffix(easyContentFiles, "chess_maps.bin"));
    CHECK_FALSE(hasSuffix(easyContentFiles, "chess_pool.yaml"));

    const auto hardContentFiles = ChessContentLoader::contentFiles(roots, Difficulty::Hard);
    CHECK(hasSuffix(hardContentFiles, "chess_pool.yaml"));
    CHECK(hasSuffix(hardContentFiles, "chess_balance_hard.yaml"));
    CHECK(hasSuffix(hardContentFiles, "chess_maps.bin"));
    CHECK_FALSE(hasSuffix(hardContentFiles, "chess_pool_easy.yaml"));

    CHECK(ChessContentLoader::difficultyPoolFile(roots, Difficulty::Easy).ends_with("chess_pool_easy.yaml"));
    CHECK(ChessContentLoader::difficultyPoolFile(roots, Difficulty::Normal).ends_with("chess_pool.yaml"));
    CHECK(ChessContentLoader::subMapFile(roots).ends_with("chess_submaps.yaml"));
}
