#include <catch2/catch_session.hpp>

#include "ChessCliController.h"
#include "ChessGameSessionTestHelpers.h"
#include "ChessProtagonist.h"
#include "ConsoleErrorReporting.h"

#include <format>
#include <iostream>
#include <string_view>

namespace
{
std::shared_ptr<const KysChess::ChessGameContent> protocolContent(KysChess::Difficulty difficulty)
{
    using namespace KysChess;
    auto data = Test::configuredMapChoiceData();
    data.difficulty = difficulty;
    data.balance.availableTalents.clear();
    for (const auto id : kChessTalentIds)
    {
        if (id == ChessTalentId::Protagonist && difficulty != Difficulty::Hard) continue;
        data.balance.availableTalents.push_back(id);
        data.balance.talents[id].description = chessTalentName(id);
    }
    data.balance.talents[ChessTalentId::Backbone].targetTier = kChessBackboneTargetTier;
    Test::Detail::appendEffectDefinition(data, 1,
        R"([{類型: 命中化功, 中毒次數: 3, 生命傷害百分比: 3, 持續幀數: 100, 每次扣內: 12, 治療內力基準: 100}])");
    Test::Detail::appendEquipment(data, 800, 0, 1, "測試裝備",
        R"([{類型: 命中忽略防禦, 忽略防禦百分比: 40}])");
    const auto& bonus = data.magicEffects.front();
    data.equipmentSynergies.push_back({{10}, 800, bonus.rules, {}, bonus.effects});
    auto& threshold = data.combos.front().thresholds.front();
    threshold.rules = data.equipment.back().rules;
    threshold.effects = data.equipment.back().effects;
    if (difficulty == Difficulty::Hard)
    {
        auto& rules = data.balance.talents.at(ChessTalentId::Protagonist);
        rules.protagonistRoleId = 96;
        rules.disciplines = {71, 72, 73, 74};
        rules.soloComboId = 75;
        auto hero = data.roles.at(10);
        hero.ID = rules.protagonistRoleId;
        hero.Cost = 2;
        hero.Name = "測試主角";
        data.roles.emplace(hero.ID, std::move(hero));
        for (const int id : rules.disciplines)
        {
            data.combos.push_back({
                .id = id,
                .name = std::format("測試本門{}", id),
                .memberRoleIds = {10, 20},
                .thresholds = {{.count = 2, .name = "測試門派"}},
            });
        }
    }
    return std::make_shared<const ChessGameContent>(std::move(data));
}
}

int main(int argc, char* argv[])
{
    configureConsoleErrorReporting();
    // Python tests exercise the native controller over real pipes with test-owned data.
    if ((argc == 2 || (argc == 4 && std::string_view(argv[2]) == "--autosave-file"))
        && std::string_view(argv[1]) == "--jsonl")
    {
        using namespace KysChess;
        ChessJsonProtocolOptions options;
        if (argc == 4) options.autosaveFile = argv[3];
        ChessCliController controller(
            [normal = protocolContent(Difficulty::Normal), hard = protocolContent(Difficulty::Hard)](Difficulty difficulty) {
                return difficulty == Difficulty::Normal ? normal
                    : difficulty == Difficulty::Hard ? hard : nullptr;
            }, std::move(options));
        return controller.runJsonl(std::cin, std::cout);
    }
    return Catch::Session().run(argc, argv);
}
