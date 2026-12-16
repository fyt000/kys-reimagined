#include "ChessGameSessionTestHelpers.h"
#include "ChessRoleDefinition.h"
#include "ChessTournament.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <ranges>
#include <stdexcept>
#include <set>

using namespace KysChess;

namespace
{

ChessTournamentSubmission submission(
    const ChessGameContent& content,
    std::string name,
    int roleId,
    int chessInstanceId)
{
    ChessTournamentSubmission result;
    result.name = std::move(name);
    result.source = result.name + ".json";
    result.payloadHash = chessSha256(result.source);
    result.composition.pieces.push_back({
        .chessInstanceId = chessInstanceId,
        .roleId = roleId,
        .tier = content.role(roleId)->Cost,
    });
    result.composition.formationSlots.assign(kChessFormationSlotCount, -1);
    // Start close to the center so the mirrored teams spend fewer frames walking.
    result.composition.formationSlots[1] = chessInstanceId;
    return result;
}

} // namespace

TEST_CASE("tournament battle seeds are deterministic and support stable offsets",
    "[chess][tournament][seed]")
{
    const auto all = ChessTournamentRunner::deriveBattleSeeds(0x12345678, 6);
    const auto first = ChessTournamentRunner::deriveBattleSeeds(0x12345678, 3);
    const auto second = ChessTournamentRunner::deriveBattleSeeds(0x12345678, 3, 3);

    REQUIRE(all.size() == 6);
    CHECK(std::ranges::equal(first, all | std::views::take(3)));
    CHECK(std::ranges::equal(second, all | std::views::drop(3)));
    CHECK(ChessTournamentRunner::deriveBattleSeeds(0x12345678, 6) == all);
    CHECK(ChessTournamentRunner::deriveBattleSeeds(0x12345679, 6) != all);
}

TEST_CASE("tournament scoring applies the player-one timeout and simultaneous-wipe rules",
    "[chess][tournament][scoring]")
{
    BattleSummary summary;
    summary.outcome = Battle::BattleOutcome::Timeout;
    CHECK(chessTournamentBattleOutcome(summary) == ChessTournamentBattleOutcome::TeamOneVictory);

    summary.outcome = Battle::BattleOutcome::PlayerVictory;
    CHECK(chessTournamentBattleOutcome(summary) == ChessTournamentBattleOutcome::TeamZeroVictory);

    summary.survivors.push_back({ 1, 1, 1, 0, 10, 0, false });
    CHECK(chessTournamentBattleOutcome(summary)
        == ChessTournamentBattleOutcome::TeamZeroVictory);

    summary.outcome = Battle::BattleOutcome::PlayerDefeat;
    CHECK(chessTournamentBattleOutcome(summary)
        == ChessTournamentBattleOutcome::TeamOneVictory);
}

TEST_CASE("round robin mirrors every pair and preserves battles and progress across worker counts",
    "[chess][tournament][round_robin][parallel]")
{
    const auto content = Test::syntheticContent(Difficulty::Hard);
    REQUIRE(content);
    REQUIRE(content->roles().size() >= 3);
    auto role = content->roles().begin();
    const int firstRoleId = role++->first;
    const int secondRoleId = role++->first;
    const int thirdRoleId = role->first;

    std::vector submissions{
        submission(*content, "甲", firstRoleId, 1001),
        submission(*content, "乙", secondRoleId, 2001),
        submission(*content, "丙", thirdRoleId, 3001),
    };
    ChessTournamentOptions options;
    options.seed = 987654321;
    options.battleSeedCount = 2;
    std::string error;
    const auto result = ChessTournamentRunner::run(
        content,
        submissions,
        options,
        error);

    INFO(error);
    REQUIRE(result);
    const auto& roundRobin = result->roundRobin;
    CHECK(roundRobin.battleSeeds
        == ChessTournamentRunner::deriveBattleSeeds(options.seed, 2));
    REQUIRE(roundRobin.pairings.size() == 3);
    REQUIRE(roundRobin.battles.size() == 12);

    for (int pairingIndex = 0; pairingIndex < 3; ++pairingIndex)
    {
        const auto& pairing = roundRobin.pairings[pairingIndex];
        for (int seedOffset = 0; seedOffset < 2; ++seedOffset)
        {
            std::vector<ChessTournamentBattleRecord> legs;
            for (const auto& battle : roundRobin.battles)
            {
                if (battle.pairingIndex == pairingIndex
                    && battle.seedSequenceIndex == seedOffset)
                {
                    legs.push_back(battle);
                }
            }
            REQUIRE(legs.size() == 2);
            CHECK(legs[0].battleSeed == roundRobin.battleSeeds[seedOffset]);
            CHECK(legs[1].battleSeed == roundRobin.battleSeeds[seedOffset]);
            CHECK(legs[0].teamZeroEntrantIndex == pairing.firstEntrantIndex);
            CHECK(legs[0].teamOneEntrantIndex == pairing.secondEntrantIndex);
            CHECK(legs[1].teamZeroEntrantIndex == pairing.secondEntrantIndex);
            CHECK(legs[1].teamOneEntrantIndex == pairing.firstEntrantIndex);
        }
    }

    const auto json = serializeChessTournamentResultJson(*result);
    CHECK(json.find('\n') != std::string::npos);
    CHECK(json.find("\"entrant_order\": \"utf8_filename_ascending\"") != std::string::npos);
    CHECK(json.find("\"side_assignment\": \"leg_0_first_entrant_is_team_zero; leg_1_swaps_sides\"") != std::string::npos);

    // Use the same three pairings and two seeds as the serial reference.
    for (const int workers : { 2, 4, 100 })
    {
        options.workerCount = workers;
        std::size_t completed{};
        bool progressValid = true;
        std::set<std::size_t> seen;
        const auto parallel = ChessTournamentRunner::run(
            content, submissions, options, error,
            [&](std::size_t count, const ChessTournamentBattleRecord& battle)
            {
                const auto index = battle.pairingIndex * options.battleSeedCount * 2
                    + battle.seedSequenceIndex * 2 + battle.leg;
                progressValid = progressValid && count == ++completed
                    && seen.insert(index).second
                    && battle == roundRobin.battles.at(index);
            });
        INFO(error);
        REQUIRE(parallel);
        CHECK(progressValid);
        CHECK(completed == roundRobin.battles.size());
        CHECK(parallel->roundRobin == roundRobin);
        CHECK(parallel->standings == result->standings);
        CHECK(parallel->championEntrantIndices == result->championEntrantIndices);
        CHECK(serializeChessTournamentResultJson(*parallel) == json);
    }
}

TEST_CASE("tied leaders are co-champions without additional battles",
    "[chess][tournament][co_champion]")
{
    const auto content = Test::syntheticContent(Difficulty::Hard);
    REQUIRE(content);
    REQUIRE_FALSE(content->roles().empty());
    const int roleId = content->roles().begin()->first;

    std::vector submissions{
        submission(*content, "甲", roleId, 1001),
        submission(*content, "乙", roleId, 1001),
    };
    ChessTournamentOptions options;
    options.seed = 246813579;
    options.battleSeedCount = 1;
    std::string error;
    const auto result = ChessTournamentRunner::run(
        content,
        std::move(submissions),
        options,
        error);

    INFO(error);
    REQUIRE(result);
    REQUIRE(result->roundRobin.battles.size() == 2);
    REQUIRE(result->standings.size() == 2);
    CHECK(result->standings[0].rank == 1);
    CHECK(result->standings[1].rank == 1);
    CHECK(result->standings[0].halfPoints == result->standings[1].halfPoints);
    CHECK(result->championEntrantIndices == std::vector{0, 1});
}

TEST_CASE("parallel tournament propagates preparation failures and callback exceptions",
    "[chess][tournament][parallel]")
{
    const auto content = Test::syntheticContent(Difficulty::Hard);
    const int roleId = content->roles().begin()->first;
    std::vector submissions{
        submission(*content, "甲", roleId, 1001),
        submission(*content, "乙", roleId, 2001),
        submission(*content, "丙", roleId, 3001),
    };
    ChessTournamentOptions options;
    options.battleSeedCount = 1;
    options.workerCount = 4;
    std::string error;
    SECTION("invalid worker count")
    {
        options.workerCount = GENERATE(0, -1);
        CHECK_FALSE(ChessTournamentRunner::run(content, submissions, options, error));
        CHECK(error == "賽事工作執行緒數量必須大於零");
    }
    SECTION("invalid formation in a later pairing")
    {
        submissions.back().composition.formationSlots.clear();
        CHECK_FALSE(ChessTournamentRunner::run(content, submissions, options, error));
        CHECK(error.find("丙") != std::string::npos);
    }
    SECTION("callback exception stops the pool and propagates to the caller")
    {
        std::size_t completed{};
        CHECK_THROWS_AS(ChessTournamentRunner::run(
            content, submissions, options, error,
            [&](std::size_t, const ChessTournamentBattleRecord&)
            {
                ++completed;
                throw std::runtime_error("停止賽事");
            }), std::runtime_error);
        CHECK(completed >= 1);
    }
}
