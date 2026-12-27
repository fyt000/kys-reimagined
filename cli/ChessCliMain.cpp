#include "BattleSetupFactory.h"
#include "ChessCliCommands.h"
#include "ChessCliController.h"
#include "ChessContentLoader.h"
#include "ChessPvp.h"
#include "ChessReplayArchive.h"
#include "ChessReplayJson.h"
#include "ChessReplayVerifier.h"
#include "ChessReplayTrace.h"
#include "ChessSaveFile.h"
#include "ChessStandaloneBattle.h"
#include "ChessTournament.h"
#include "ChessTournamentTasks.h"
#include "ConsoleErrorReporting.h"
#include "HeadlessBattleRunner.h"
#include "Utf8Path.h"

#include <CLI/CLI.hpp>
#include <boost/algorithm/string/predicate.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace
{

struct Arguments
{
    std::string command = "play";
    std::filesystem::path replayPath;
    std::filesystem::path tournamentDirectory;
    std::filesystem::path firstSave;
    std::filesystem::path secondSave;
    std::filesystem::path outputPath;
    std::filesystem::path jsonOutputPath;
    std::filesystem::path dataRoot;
    std::filesystem::path configRoot;
    std::filesystem::path autosaveFile;
    std::optional<std::filesystem::path> traceOutputPath;
    KysChess::Difficulty difficulty = KysChess::Difficulty::Normal;
    std::uint64_t seed = 1;
    std::optional<KysChess::ChessTalentId> talent;
    int battleSeedCount = KysChess::kDefaultChessTournamentBattleSeedCount;
    std::optional<int> workerCount;
    int seedSequenceIndex{};
    int leg{};
    std::size_t replaySequence{};
    KysChess::ChessCliOutputMode mode = KysChess::ChessCliOutputMode::Human;
    bool jsonl{};
    bool mcp{};
    bool search{};
    bool difficultySpecified{};
    bool autosaveFileSpecified{};
};

struct ArgumentParseResult
{
    Arguments arguments;
    bool help{};
    std::string error;
};

void printUsage(std::ostream& output)
{
    output << "用法：\n"
              "  kys_chess_cli [play] [--difficulty easy|normal|hard] [--seed N] [--talent ID] [--compact]\n"
              "  kys_chess_cli new [--difficulty easy|normal|hard] [--seed N] [--talent ID] [--compact|--json]\n"
              "  kys_chess_cli --jsonl [--search] [--data-root 路徑] [--config-root 路徑] [--autosave-file 路徑]\n"
              "  kys_chess_cli --mcp [--data-root 路徑] [--config-root 路徑] [--autosave-file 路徑]\n"
              "  kys_chess_cli validate-content [--difficulty easy|normal|hard] [--data-root 路徑] [--config-root 路徑]\n"
              "  kys_chess_cli verify <重播檔>\n"
              "  kys_chess_cli replay-prefix <存檔> --sequence N --output <新存檔>\n"
              "  kys_chess_cli verify-pvp <離線對戰存檔> [--trace-output 決策快照.jsonl]\n"
              "  kys_chess_cli pvp-battle <我方存檔> <對方存檔> --seed <戰鬥種子> [--json]\n"
              "  kys_chess_cli tournament <存檔目錄> --seed N [--battle-seeds N] [--jobs N] [--output 報告.md] [--json-output 結果.json] [--json]\n"
              "  kys_chess_cli tournament-battle <存檔甲> <存檔乙> --seed N --seed-index N --leg 0|1 [--json]\n"
              "\n共用選項：\n"
              "  --data-root <路徑>       遊戲資料根目錄\n"
              "  --config-root <路徑>     棋局配置根目錄\n"
              "  --autosave-file <路徑>  JSONL/MCP 自動存檔，指定時預設啟用自動存檔\n"
              "  --search                僅限 JSONL，啟用唯讀戰鬥試算，不計入重播\n"
              "  -h, --help               顯示本說明\n"
              "\n";
    output << KysChess::ChessCliController::helpText();
}

ArgumentParseResult parseArguments(int argc, char** argv)
{
    ArgumentParseResult result;
    auto& args = result.arguments;
    CLI::App app{"金群自走棋"};
    // Shared options can precede or follow the command. No command means interactive play.
    app.fallthrough()->require_subcommand(0, 1);
    auto* play = app.add_subcommand("play");
    auto* create = app.add_subcommand("new");
    auto* validate = app.add_subcommand("validate-content");
    auto* verify = app.add_subcommand("verify");
    auto* prefix = app.add_subcommand("replay-prefix");
    auto* verifyPvp = app.add_subcommand("verify-pvp");
    auto* tournament = app.add_subcommand("tournament");
    auto* battle = app.add_subcommand("tournament-battle");
    auto* pvp = app.add_subcommand("pvp-battle");
    for (auto* command : {verify, prefix, verifyPvp})
        command->add_option("存檔", args.replayPath)->required();
    // Vector options interpret bracketed filenames as lists.
    tournament->add_option("存檔目錄", args.tournamentDirectory)->required();
    for (auto* command : {battle, pvp})
    {
        command->add_option("甲方存檔", args.firstSave)->required();
        command->add_option("乙方存檔", args.secondSave)->required();
    }

    auto flag = [&](const char* name, bool& value) {
        return app.add_flag(name, value)->disable_flag_override()->multi_option_policy(CLI::MultiOptionPolicy::Throw);
    };
    bool compact{}, json{};
    auto* jsonl = flag("--jsonl", args.jsonl);
    auto* mcp = flag("--mcp", args.mcp)->excludes(jsonl);
    auto* search = flag("--search", args.search)->needs(jsonl);
    auto* compactOption = flag("--compact", compact);
    auto* jsonOption = flag("--json", json)->excludes(compactOption);
    auto* dataRoot = app.add_option("--data-root", args.dataRoot);
    auto* configRoot = app.add_option("--config-root", args.configRoot);
    auto* autosave = app.add_option("--autosave-file", args.autosaveFile);
    auto* trace = app.add_option("--trace-output", args.traceOutputPath);
    auto* output = app.add_option("--output", args.outputPath);
    auto* jsonOutput = app.add_option("--json-output", args.jsonOutputPath);

    auto* difficulty = app.add_option_function<std::string>("--difficulty", [&](const std::string& text) {
        const auto parsed = KysChess::parseChessCliDifficulty(text);
        if (!parsed) throw CLI::ValidationError("--difficulty 必須是 easy、normal 或 hard");
        args.difficulty = *parsed;
    });
    auto* talent = app.add_option_function<std::string>("--talent", [&](const std::string& text) {
        args.talent = KysChess::parseChessTalent(text);
        if (!args.talent)
            throw CLI::ValidationError("--talent 必須是 divine_arms、late_bloomer、gambler、backbone、alliance 或 protagonist");
    });
    auto* seed = app.add_option_function<std::string>("--seed", [&](const std::string& text) {
        const auto parsed = KysChess::parseChessCliSeed(text);
        if (!parsed) throw CLI::ValidationError("--seed 必須是十進位整數或 0x 十六進位整數");
        args.seed = *parsed;
    });
    // Counts use decimal even with leading zeros. Only seeds accept hexadecimal.
    auto number = [&](const char* name, auto& target, int minimum, int maximum = std::numeric_limits<int>::max()) {
        return app.add_option_function<std::string>(name, [=, &target](const std::string& text) {
            int value{};
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (error != std::errc{} || end != text.data() + text.size() || value < minimum || value > maximum)
                throw CLI::ValidationError(std::format("{} 必須是 {} 到 {} 之間的整數", name, minimum, maximum));
            target = value;
        });
    };
    auto* battleSeeds = number("--battle-seeds", args.battleSeedCount, 1);
    auto* jobs = number("--jobs", args.workerCount, 1);
    auto* seedIndex = number("--seed-index", args.seedSequenceIndex, 0);
    auto* sequence = number("--sequence", args.replaySequence, 0);
    auto* leg = number("--leg", args.leg, 0, 1);
    tournament->needs(seed);
    pvp->needs(seed);
    battle->needs(seed)->needs(seedIndex)->needs(leg);
    prefix->needs(sequence)->needs(output);

    try
    {
        app.parse(argc, argv);
    }
    catch (const CLI::CallForHelp&)
    {
        result.help = true;
        return result;
    }
    catch (const CLI::ParseError& error)
    {
        result.error = error.what();
        return result;
    }

    const auto selected = app.get_subcommands();
    auto* command = selected.empty() ? play : selected.front();
    args.command = command->get_name();
    args.mode = json ? KysChess::ChessCliOutputMode::Json
        : compact ? KysChess::ChessCliOutputMode::Compact : KysChess::ChessCliOutputMode::Human;
    args.difficultySpecified = difficulty->count() != 0;
    args.autosaveFileSpecified = autosave->count() != 0;
    const auto roots = dataRoot->count()
        ? KysChess::chessContentRootsForDataRoot(args.dataRoot)
        : KysChess::discoverChessContentRoots(KysChess::currentExecutablePath());
    args.dataRoot = roots.dataRoot;
    if (!configRoot->count()) args.configRoot = roots.configRoot;

    if (args.jsonl || args.mcp)
    {
        if (!selected.empty() || std::ranges::any_of(app.get_options(), [&](const CLI::Option* option) {
            return option->count() && option != jsonl && option != mcp && option != dataRoot
                && option != configRoot && option != autosave && option != search;
        }))
            result.error = args.mcp
                ? "--mcp 只可搭配 --data-root、--config-root 與 --autosave-file"
                : "--jsonl 只可搭配 --data-root、--config-root、--autosave-file 與 --search";
        return result;
    }

    auto allow = [&](CLI::Option* option, std::initializer_list<CLI::App*> commands) {
        if (option->count() && !std::ranges::contains(commands, command) && result.error.empty())
            result.error = std::format("指令 {} 不支援 {}", args.command, option->get_name());
    };
    if (args.autosaveFileSpecified) result.error = "--autosave-file 只支援 JSONL 或 MCP 模式";
    else if (jobs->count() && command != tournament) result.error = "--jobs 只適用於 tournament";
    else if (command == play && json) result.error = "互動模式不支援 --json；機器通訊請使用 --jsonl，單次建立請使用 new --json";
    else if (command == pvp && args.seed > std::numeric_limits<std::uint32_t>::max())
        result.error = "pvp-battle 必須指定 32 位元無號整數的 --seed";
    allow(difficulty, {play, create, validate});
    allow(talent, {play, create});
    allow(seed, {play, create, tournament, battle, pvp});
    allow(compactOption, {play, create});
    allow(jsonOption, {create, tournament, battle, pvp});
    allow(battleSeeds, {tournament});
    allow(jsonOutput, {tournament});
    allow(output, {tournament, prefix});
    allow(seedIndex, {battle});
    allow(leg, {battle});
    allow(sequence, {prefix});
    allow(trace, {verifyPvp});

    if (command == verifyPvp && args.traceOutputPath
        && (std::filesystem::weakly_canonical(*args.traceOutputPath) == std::filesystem::weakly_canonical(args.replayPath)
            || (std::filesystem::exists(*args.traceOutputPath) && std::filesystem::exists(args.replayPath)
                && std::filesystem::equivalent(*args.traceOutputPath, args.replayPath))))
        result.error = "決策快照輸出不可覆寫原始存檔";
    return result;
}

std::optional<std::string> readText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(input), {});
}

bool writeText(const std::filesystem::path& path, std::string_view text)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    return output.good();
}

KysChess::Difficulty replayDifficulty(const KysChess::ChessReplay& replay)
{
    return replay.header.difficulty == "easy"
        ? KysChess::Difficulty::Easy
        : replay.header.difficulty == "hard"
            ? KysChess::Difficulty::Hard
            : KysChess::Difficulty::Normal;
}

std::vector<std::filesystem::path> tournamentSavePaths(
    const std::filesystem::path& directory)
{
    std::vector<std::filesystem::path> result;
    if (!std::filesystem::is_directory(directory))
    {
        return result;
    }
    for (const auto& entry : std::filesystem::directory_iterator(directory))
    {
        if (!entry.is_regular_file())
        {
            continue;
        }
        if (boost::iequals(entry.path().extension().string(), ".json"))
        {
            result.push_back(entry.path());
        }
    }
    std::ranges::sort(result, {}, [](const auto& path) {
        return path.generic_u8string();
    });
    return result;
}

std::optional<KysChess::ChessTournamentSubmission> loadTournamentSubmission(
    const std::shared_ptr<const KysChess::ChessGameContent>& content,
    const std::filesystem::path& path,
    std::string& error)
{
    const auto payload = readText(path);
    if (!payload)
    {
        error = std::format("無法讀取參賽存檔 {}", KysChess::pathToUtf8(path));
        return std::nullopt;
    }
    const auto verification = KysChess::ChessPvpSaveVerifier::verify(
        content,
        *payload);
    if (!verification.valid)
    {
        error = std::format(
            "參賽存檔 {} 驗證失敗（序號 {}）：{}",
            KysChess::pathToUtf8(path),
            verification.sequence,
            verification.message);
        return std::nullopt;
    }

    KysChess::ChessTournamentSubmission result;
    result.name = KysChess::pathToUtf8(path.stem());
    result.source = KysChess::pathToUtf8(path.filename());
    result.payloadHash = KysChess::chessSha256(*payload);
    result.composition = verification.composition;
    return result;
}

std::optional<KysChess::ChessTournamentBattleRecord> runPvpBattle(
    const std::shared_ptr<const KysChess::ChessGameContent>& content,
    const KysChess::ChessTournamentSubmission& first,
    const KysChess::ChessTournamentSubmission& second,
    std::uint32_t seed,
    std::string& error)
{
    using namespace KysChess;
    ChessStandaloneBattleRequest request;
    request.stableBattleId = "offline_pvp";
    request.rootSeed = seed;
    request.battleSeed = seed;
    request.mapId = ChessPvpMapLayout::BattleId;
    request.layout = PreparedChessBattleLayout::PvpArena;
    request.teams[0] = chessStandaloneBattleTeam(first.composition);
    request.teams[1] = chessStandaloneBattleTeam(second.composition);
    auto build = ChessStandaloneBattle::prepare(content, request, error);
    if (!build)
    {
        return std::nullopt;
    }
    auto input = BattleSetupFactory::build(
        build->preparedBattle, *build->content, kChessBattleFrameLimit);
    const auto result = HeadlessBattleRunner::run(std::move(input));
    ChessTournamentBattleRecord record;
    record.battleSeed = seed;
    record.teamOneEntrantIndex = 1;
    record.outcome = chessTournamentBattleOutcome(result.summary);
    record.engineOutcome = result.summary.outcome;
    record.endFrame = result.summary.endFrame;
    record.digest = result.digest;
    return record;
}

std::string tournamentBattleOutcomeText(
    const KysChess::ChessTournamentBattleRecord& battle,
    const std::vector<KysChess::ChessTournamentSubmission>& submissions)
{
    using KysChess::ChessTournamentBattleOutcome;
    switch (battle.outcome)
    {
    case ChessTournamentBattleOutcome::TeamZeroVictory:
        return submissions[battle.teamZeroEntrantIndex].name + " 勝";
    case ChessTournamentBattleOutcome::TeamOneVictory:
        return submissions[battle.teamOneEntrantIndex].name + " 勝";
    case ChessTournamentBattleOutcome::Draw:
        return "和局";
    }
    std::unreachable();
}

std::string_view tournamentEntrantBattleOutcome(
    const KysChess::ChessTournamentBattleRecord& battle,
    int entrantIndex)
{
    using KysChess::ChessTournamentBattleOutcome;
    assert(entrantIndex == battle.teamZeroEntrantIndex
        || entrantIndex == battle.teamOneEntrantIndex);
    if (battle.outcome == ChessTournamentBattleOutcome::Draw)
    {
        return "D";
    }
    const int winnerIndex = battle.outcome == ChessTournamentBattleOutcome::TeamZeroVictory
        ? battle.teamZeroEntrantIndex
        : battle.teamOneEntrantIndex;
    return entrantIndex == winnerIndex ? "W" : "L";
}

std::string markdownTableText(std::string_view source)
{
    std::string result;
    result.reserve(source.size());
    for (const char value : source)
    {
        if (value == '|')
        {
            result += "\\|";
        }
        else if (value == '\r' || value == '\n')
        {
            result += ' ';
        }
        else
        {
            result += value;
        }
    }
    return result;
}

std::string tournamentMatrixCell(
    const KysChess::ChessTournamentResult& result,
    int rowEntrantIndex,
    int columnEntrantIndex)
{
    using namespace KysChess;
    assert(rowEntrantIndex != columnEntrantIndex);
    const auto pairing = std::ranges::find_if(
        result.roundRobin.pairings,
        [=](const auto& candidate) {
            return candidate.firstEntrantIndex == std::min(rowEntrantIndex, columnEntrantIndex)
                && candidate.secondEntrantIndex == std::max(rowEntrantIndex, columnEntrantIndex);
        });
    assert(pairing != result.roundRobin.pairings.end());
    const int pairingIndex = static_cast<int>(std::distance(
        result.roundRobin.pairings.begin(),
        pairing));

    std::string seedResults;
    for (int seedIndex = 0; seedIndex < static_cast<int>(result.roundRobin.battleSeeds.size()); ++seedIndex)
    {
        const ChessTournamentBattleRecord* rowAsTeamZero = nullptr;
        const ChessTournamentBattleRecord* rowAsTeamOne = nullptr;
        for (const auto& battle : result.roundRobin.battles)
        {
            if (battle.pairingIndex != pairingIndex
                || battle.seedSequenceIndex != seedIndex)
            {
                continue;
            }
            if (battle.teamZeroEntrantIndex == rowEntrantIndex)
            {
                rowAsTeamZero = &battle;
            }
            if (battle.teamOneEntrantIndex == rowEntrantIndex)
            {
                rowAsTeamOne = &battle;
            }
        }
        assert(rowAsTeamZero);
        assert(rowAsTeamOne);
        if (!seedResults.empty())
        {
            seedResults += ", ";
        }
        seedResults += std::format(
            "{}/{}",
            tournamentEntrantBattleOutcome(*rowAsTeamZero, rowEntrantIndex),
            tournamentEntrantBattleOutcome(*rowAsTeamOne, rowEntrantIndex));
    }

    const int rowHalfPoints = pairing->firstEntrantIndex == rowEntrantIndex
        ? pairing->firstHalfPoints
        : pairing->secondHalfPoints;
    const int columnHalfPoints = pairing->firstEntrantIndex == columnEntrantIndex
        ? pairing->firstHalfPoints
        : pairing->secondHalfPoints;
    return std::format(
        "**{}–{}** · [{}]",
        chessTournamentHalfPointsText(rowHalfPoints),
        chessTournamentHalfPointsText(columnHalfPoints),
        seedResults);
}

void printTournamentMarkdownResult(
    const KysChess::ChessTournamentResult& result,
    std::ostream& output)
{
    using namespace KysChess;
    output << "# 賽事結果\n\n";
    output << std::format("- 賽事種子：`0x{:016x}`\n", result.options.seed);
    output << "- 賽制：完整循環賽；最高總分相同者並列冠軍，不另行加賽。\n";
    output << "- 參賽順序：依 UTF-8 檔名升冪排列並指派索引。\n";
    output << "- 隊伍分配：場次 0 由配對第一位擔任隊伍 0；場次 1 交換雙方。\n\n";

    output << "## 參賽陣容\n\n";
    output << "| 索引 | 陣容 | 檔名 |\n";
    output << "|---:|---|---|\n";
    for (int index = 0; index < static_cast<int>(result.submissions.size()); ++index)
    {
        const auto& submission = result.submissions[index];
        output << std::format(
            "| {} | {} | {} |\n",
            index,
            markdownTableText(submission.name),
            markdownTableText(submission.source));
    }

    output << "\n## 共用戰鬥種子\n\n";
    output << "| 種子序號 | 戰鬥種子 |\n";
    output << "|---:|---:|\n";
    for (int index = 0; index < static_cast<int>(result.roundRobin.battleSeeds.size()); ++index)
    {
        output << std::format("| S{} | {} |\n", index, result.roundRobin.battleSeeds[index]);
    }

    output << "\n## 陣容對戰矩陣\n\n";
    output << "每格皆從左側列陣容的角度顯示，格式為 `總分 · [S0, S1, S2]`。"
           << "例如 `3–3 · [L/W, L/W, W/L]` 中，每個結果的第一個字母是該陣容擔任隊伍 0 時的結果，"
           << "第二個字母是擔任隊伍 1 時的結果；`W`、`L`、`D` 分別代表勝、敗、和。\n\n";
    output << "| 陣容 \\ 對手 |";
    for (const auto& submission : result.submissions)
    {
        output << ' ' << markdownTableText(submission.name) << " |";
    }
    output << "\n|---|";
    for (std::size_t index = 0; index < result.submissions.size(); ++index)
    {
        output << "---|";
    }
    output << '\n';
    for (int row = 0; row < static_cast<int>(result.submissions.size()); ++row)
    {
        output << "| " << markdownTableText(result.submissions[row].name) << " |";
        for (int column = 0; column < static_cast<int>(result.submissions.size()); ++column)
        {
            output << ' ';
            if (row == column)
            {
                output << "—";
            }
            else
            {
                output << tournamentMatrixCell(result, row, column);
            }
            output << " |";
        }
        output << '\n';
    }

    output << "\n## 逐場戰鬥紀錄\n\n";
    int battleIndex = 0;
    for (const auto& battle : result.roundRobin.battles)
    {
        output << std::format(
            "- `#{:03}` 配對 {} · S{}=`{}` · 場次 {} · 隊伍 0：{} · 隊伍 1：{} · **{}**\n",
            battleIndex + 1,
            battle.pairingIndex,
            battle.seedSequenceIndex,
            battle.battleSeed,
            battle.leg,
            markdownTableText(result.submissions[battle.teamZeroEntrantIndex].name),
            markdownTableText(result.submissions[battle.teamOneEntrantIndex].name),
            tournamentBattleOutcomeText(battle, result.submissions));
        ++battleIndex;
    }

    output << "\n## 最終排名\n\n";
    output << "| 名次 | 索引 | 陣容 | 總分 | 勝 | 和 | 敗 |\n";
    output << "|---:|---:|---|---:|---:|---:|---:|\n";
    for (const auto& standing : result.standings)
    {
        output << std::format(
            "| {} | {} | {} | {} | {} | {} | {} |\n",
            standing.rank,
            standing.entrantIndex,
            markdownTableText(result.submissions[standing.entrantIndex].name),
            chessTournamentHalfPointsText(standing.halfPoints),
            standing.battleWins,
            standing.battleDraws,
            standing.battleLosses);
    }
    output << "\n## "
           << (result.championEntrantIndices.size() > 1 ? "並列冠軍" : "冠軍")
           << "\n\n";
    for (const int entrantIndex : result.championEntrantIndices)
    {
        output << "- " << result.submissions[entrantIndex].name << '\n';
    }
    output << "\n## 單場重現\n\n";
    output << "請依配對順序傳入 `<第一存檔> <第二存檔>`，再指定相同種子序號與場次。\n\n";
    output << "```powershell\n";
    output << "kys_chess_cli tournament-battle <第一存檔> <第二存檔> --seed <賽事種子> --seed-index <序號> --leg <0|1>\n";
    output << "```\n";
}

}

int main(int argc, char** argv)
{
    configureConsoleErrorReporting();
#ifdef _WIN32
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
#endif
    using namespace KysChess;
    const auto parsed = parseArguments(argc, argv);
    if (parsed.help)
    {
        printUsage(std::cout);
        return 0;
    }
    if (!parsed.error.empty())
    {
        std::cerr << "錯誤：" << parsed.error << "\n\n";
        printUsage(std::cerr);
        return 2;
    }
    const auto& arguments = parsed.arguments;
    std::map<Difficulty, std::shared_ptr<const ChessGameContent>> cache;
    const auto provider = [&](Difficulty difficulty) -> std::shared_ptr<const ChessGameContent> {
        if (const auto found = cache.find(difficulty); found != cache.end())
        {
            return found->second;
        }
        ChessContentLoadOptions options;
        options.dataRoot = arguments.dataRoot;
        options.configRoot = arguments.configRoot;
        options.difficulty = difficulty;
        options.diagnostics = [](const ChessDiagnostic& diagnostic) {
            std::cerr << "[" << diagnostic.source << "] " << diagnostic.message << '\n';
        };
        auto loaded = ChessContentLoader::load(options);
        if (!loaded)
        {
            return {};
        }
        auto content = std::make_shared<const ChessGameContent>(std::move(*loaded));
        cache.emplace(difficulty, content);
        return content;
    };

    if (arguments.command == "validate-content")
    {
        const std::array allDifficulties{
            Difficulty::Easy,
            Difficulty::Normal,
            Difficulty::Hard,
        };
        const auto difficultyLabel = [](Difficulty difficulty) -> std::string_view
        {
            switch (difficulty)
            {
            case Difficulty::Easy: return "easy";
            case Difficulty::Normal: return "normal";
            case Difficulty::Hard: return "hard";
            }
            assert(false);
            return {};
        };
        bool valid = true;
        for (const auto difficulty : allDifficulties)
        {
            if (arguments.difficultySpecified && arguments.difficulty != difficulty)
            {
                continue;
            }
            if (provider(difficulty))
            {
                std::cout << "內容驗證成功：" << difficultyLabel(difficulty) << '\n';
            }
            else
            {
                std::cerr << "內容驗證失敗：" << difficultyLabel(difficulty) << '\n';
                valid = false;
            }
        }
        return valid ? 0 : 1;
    }

    if (arguments.command == "replay-prefix")
    {
        const auto source = readChessCheckpointFile(arguments.replayPath);
        if (!source)
        {
            std::cerr << "無法讀取存檔：" << source.error() << '\n';
            return 2;
        }
        const auto content = provider(replayDifficulty(source->replay));
        if (!content)
        {
            return 2;
        }
        auto reconstruction = ChessReplayVerifier::reconstructPrefix(
            content,
            source->replay,
            arguments.replaySequence);
        if (!reconstruction.verification.valid)
        {
            std::cerr << "序號 " << reconstruction.verification.sequence
                      << "：" << reconstruction.verification.message << '\n';
            return 1;
        }
        assert(reconstruction.reconstructedSession);
        const auto label = source->label.empty()
            ? std::format("重播前綴序號 {}", arguments.replaySequence)
            : std::format(
                  "{}（重播前綴序號 {}）",
                  source->label,
                  arguments.replaySequence);
        const auto checkpoint = ChessSessionCheckpoint::capture(
            *reconstruction.reconstructedSession,
            source->saveRevision + 1,
            label);
        const auto written = writeChessCheckpointFile(
            arguments.outputPath,
            checkpoint);
        if (!written)
        {
            std::cerr << "無法寫入存檔：" << written.error() << '\n';
            return 2;
        }
        std::cout << std::format(
            "已驗證並匯出重播前綴序號 {}：{}\n",
            arguments.replaySequence,
            pathToUtf8(std::filesystem::absolute(arguments.outputPath).lexically_normal()));
        return 0;
    }

    if (arguments.command == "verify")
    {
        ChessReplayArchiveError archiveError;
        auto jsonl = arguments.replayPath.extension() == ".kysreplay"
            ? ChessReplayArchive::readReplayJsonl(arguments.replayPath, archiveError)
            : readText(arguments.replayPath);
        if (!jsonl)
        {
            std::cerr << "無法讀取重播檔案\n";
            return 2;
        }
        ChessReplayJsonError parseError;
        const auto replay = parseChessReplayJsonl(*jsonl, parseError);
        if (!replay)
        {
            std::cerr << parseError.message << '\n';
            return 2;
        }
        const auto content = provider(replayDifficulty(*replay));
        if (!content)
        {
            return 2;
        }
        const auto verification = ChessReplayVerifier::verify(content, *replay);
        if (!verification.valid)
        {
            std::cerr << "序號 " << verification.sequence << "：" << verification.message << '\n';
            return 1;
        }
        std::cout << "重播驗證成功\n";
        return 0;
    }

    if (arguments.command == "verify-pvp")
    {
        const auto payload = readText(arguments.replayPath);
        if (!payload)
        {
            std::cerr << "無法讀取離線對戰存檔\n";
            return 2;
        }
        const auto content = provider(Difficulty::Hard);
        if (!content)
        {
            return 2;
        }
        std::ofstream traceOutput;
        std::optional<ChessReplayTraceWriter> traceWriter;
        ChessReplayObserver observer;
        if (arguments.traceOutputPath)
        {
            traceOutput.open(*arguments.traceOutputPath, std::ios::binary | std::ios::trunc);
            if (!traceOutput)
            {
                std::cerr << "無法寫入決策快照\n";
                return 2;
            }
            traceWriter.emplace(traceOutput, *content);
            observer = [&](const ChessReplayObservation& step) {
                traceWriter->observe(step.sequence, step.session);
            };
        }
        ChessPvpSaveVerifier verifier(content, *payload, std::move(observer));
        while (!verifier.finished())
        {
            verifier.step(1, std::numeric_limits<int>::max());
        }
        const auto verification = verifier.takeResult();
        if (traceWriter)
        {
            traceWriter->finish(verification);
            traceOutput.flush();
            if (!traceOutput)
            {
                std::cerr << "寫入決策快照失敗\n";
                return 2;
            }
        }
        if (!verification.valid)
        {
            std::cerr << "序號 " << verification.sequence << "：" << verification.message << '\n';
            return 1;
        }
        std::cout << "離線對戰存檔驗證成功\n";
        return 0;
    }

    if (arguments.command == "tournament"
        || arguments.command == "tournament-battle"
        || arguments.command == "pvp-battle")
    {
        const auto content = provider(Difficulty::Hard);
        if (!content)
        {
            return 2;
        }
        if (arguments.command == "tournament-battle" || arguments.command == "pvp-battle")
        {
            std::string error;
            auto first = loadTournamentSubmission(content, arguments.firstSave, error);
            if (!first)
            {
                std::cerr << error << '\n';
                return 2;
            }
            auto second = loadTournamentSubmission(content, arguments.secondSave, error);
            if (!second)
            {
                std::cerr << error << '\n';
                return 2;
            }
            const auto battle = arguments.command == "pvp-battle"
                ? runPvpBattle(content, *first, *second, static_cast<std::uint32_t>(arguments.seed), error)
                : ChessTournamentRunner::runBattle(
                    content,
                    *first,
                    *second,
                    arguments.seed,
                    arguments.seedSequenceIndex,
                    arguments.leg,
                    error);
            if (!battle)
            {
                std::cerr << error << '\n';
                return 1;
            }
            if (arguments.mode == ChessCliOutputMode::Json)
            {
                std::string_view outcome;
                switch (battle->outcome)
                {
                case ChessTournamentBattleOutcome::TeamZeroVictory:
                    outcome = battle->teamZeroEntrantIndex == 0 ? "first_victory" : "second_victory";
                    break;
                case ChessTournamentBattleOutcome::TeamOneVictory:
                    outcome = battle->teamOneEntrantIndex == 0 ? "first_victory" : "second_victory";
                    break;
                case ChessTournamentBattleOutcome::Draw:
                    outcome = "draw";
                    break;
                }
                std::cout << std::format(
                    "{{\"{}\":\"0x{:016x}\",\"seed_sequence_index\":{},\"battle_seed\":{},\"leg\":{},\"outcome\":\"{}\",\"end_frame\":{},\"digest_sha256\":\"{}\"}}\n",
                    arguments.command == "pvp-battle" ? "root_seed" : "tournament_seed",
                    arguments.seed,
                    battle->seedSequenceIndex,
                    battle->battleSeed,
                    battle->leg,
                    outcome,
                    battle->endFrame,
                    chessSha256Hex(battle->digest));
            }
            else
            {
                const std::vector submissions{*first, *second};
                std::cout << std::format(
                    "種子序號 [{}]，戰鬥種子 {}，場次 {}：{}（隊伍 0） vs {}（隊伍 1） -> {}，{} 幀，{}\n",
                    battle->seedSequenceIndex,
                    battle->battleSeed,
                    battle->leg,
                    submissions[battle->teamZeroEntrantIndex].name,
                    submissions[battle->teamOneEntrantIndex].name,
                    tournamentBattleOutcomeText(*battle, submissions),
                    battle->endFrame,
                    chessSha256Hex(battle->digest));
            }
            return 0;
        }

        auto savePaths = tournamentSavePaths(arguments.tournamentDirectory);
        const auto saveDirectory = std::filesystem::absolute(arguments.tournamentDirectory).lexically_normal();
        const std::array outputPaths{
            arguments.outputPath,
            arguments.jsonOutputPath,
        };
        if (!arguments.outputPath.empty()
            && !arguments.jsonOutputPath.empty()
            && std::filesystem::absolute(arguments.outputPath).lexically_normal()
                == std::filesystem::absolute(arguments.jsonOutputPath).lexically_normal())
        {
            std::cerr << "Markdown 報告與 JSON 結果必須使用不同的輸出路徑\n";
            return 2;
        }
        for (const auto& outputPath : outputPaths)
        {
            if (outputPath.empty())
            {
                continue;
            }
            const auto outputDirectory = std::filesystem::absolute(
                outputPath).lexically_normal().parent_path();
            if (saveDirectory == outputDirectory)
            {
                std::cerr << "賽事結果不可寫入參賽存檔目錄，避免下次執行誤當成參賽存檔\n";
                return 2;
            }
        }
        if (savePaths.size() < 2)
        {
            std::cerr << "參賽目錄至少需要兩個 .json 存檔\n";
            return 2;
        }
        ChessTournamentOptions options;
        options.seed = arguments.seed;
        options.battleSeedCount = arguments.battleSeedCount;
#ifdef __EMSCRIPTEN__
        options.workerCount = arguments.workerCount.value_or(1);
#else
        options.workerCount = arguments.workerCount.value_or(
            static_cast<int>(std::max(1u, std::thread::hardware_concurrency() / 2)));
#endif
        std::vector<ChessTournamentSubmission> submissions(savePaths.size());
        std::cerr << "正在驗證 " << savePaths.size() << " 份存檔，使用 "
                  << options.workerCount << " 個工作執行緒\n";
        const auto verificationError = runTournamentTasks(submissions, options.workerCount,
            [&](std::size_t index, std::string& error) {
                return loadTournamentSubmission(content, savePaths[index], error);
            },
            [&](std::size_t verified, const ChessTournamentSubmission& submission) {
                std::cerr << "已驗證 " << verified << '/' << savePaths.size() << "：" << submission.name << '\n';
            });
        if (!verificationError.empty())
        {
            std::cerr << verificationError << '\n';
            return 2;
        }
        std::cerr << "開始賽事戰鬥，使用 " << options.workerCount << " 個工作執行緒\n";
        std::string error;
        const auto result = ChessTournamentRunner::run(
            content,
            std::move(submissions),
            options,
            error,
            [](std::size_t completed, const ChessTournamentBattleRecord&) {
                std::cerr << '\r' << "已完成 " << completed << " 場戰鬥" << std::flush;
            });
        std::cerr << '\n';
        if (!result)
        {
            std::cerr << error << '\n';
            return 1;
        }
        std::ostringstream reportOutput;
        printTournamentMarkdownResult(*result, reportOutput);
        const auto report = std::move(reportOutput).str();
        const auto json = serializeChessTournamentResultJson(*result);
        if (json.empty())
        {
            std::cerr << "無法序列化賽事結果\n";
            return 1;
        }
        if (!arguments.outputPath.empty()
            && !writeText(arguments.outputPath, report))
        {
            std::cerr << "無法寫出 Markdown 賽事報告 " << pathToUtf8(arguments.outputPath) << '\n';
            return 2;
        }
        if (!arguments.jsonOutputPath.empty()
            && !writeText(arguments.jsonOutputPath, json))
        {
            std::cerr << "無法寫出 JSON 賽事結果 " << pathToUtf8(arguments.jsonOutputPath) << '\n';
            return 2;
        }
        if (arguments.mode == ChessCliOutputMode::Json)
        {
            std::cout << json << '\n';
        }
        else
        {
            std::cout << report;
            if (!arguments.outputPath.empty())
            {
                std::cout << "Markdown 報告已寫入：" << pathToUtf8(arguments.outputPath) << '\n';
            }
            if (!arguments.jsonOutputPath.empty())
            {
                std::cout << "JSON 結果已寫入：" << pathToUtf8(arguments.jsonOutputPath) << '\n';
            }
        }
        return 0;
    }

    ChessJsonProtocolOptions protocolOptions;
    protocolOptions.enableSearch = arguments.search;
    if (arguments.autosaveFileSpecified)
    {
        protocolOptions.autosaveFile = arguments.autosaveFile;
    }
    ChessCliController controller(provider, std::move(protocolOptions));
    if (arguments.mcp)
    {
        return controller.runMcp(std::cin, std::cout);
    }
    if (arguments.jsonl)
    {
        return controller.runJsonl(std::cin, std::cout);
    }
    auto initialOutput = controller.newSession(
        arguments.difficulty,
        arguments.seed,
        arguments.mode,
        arguments.talent);
    std::cout << initialOutput;
    if (!initialOutput.empty() && !initialOutput.ends_with('\n'))
    {
        std::cout << '\n';
    }
    if (arguments.command == "new")
    {
        return 0;
    }
    return controller.runInteractive(std::cin, std::cout, arguments.mode);
}
