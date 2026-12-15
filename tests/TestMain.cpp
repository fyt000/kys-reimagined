#include <catch2/catch_session.hpp>

#include "ChessCliController.h"
#include "ChessGameSessionTestHelpers.h"
#include "ConsoleErrorReporting.h"

#include <iostream>
#include <string_view>

namespace
{
std::shared_ptr<const KysChess::ChessGameContent> protocolContent()
{
    using namespace KysChess;
    auto data = Test::configuredMapChoiceData();
    data.balance.availableTalents.assign(kChessTalentIds.begin(), kChessTalentIds.end());
    for (const auto id : kChessTalentIds)
    {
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
            [content = protocolContent()](Difficulty difficulty) {
                return difficulty == Difficulty::Normal ? content : nullptr;
            }, std::move(options));
        return controller.runJsonl(std::cin, std::cout);
    }
    return Catch::Session().run(argc, argv);
}
