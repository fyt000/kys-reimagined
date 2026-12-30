#include "SwarmGame.h"
#include "ChessContentLoader.h"
#include "ConsoleErrorReporting.h"

#include <CLI/CLI.hpp>
#include <glaze/json.hpp>

#include <chrono>
#include <iostream>
#include <limits>
#include <map>
#include <numeric>

namespace KysChess::Swarm::Sim
{

struct Options
{
    std::uint32_t seed = 124;
    int runs = 1, seconds{}, hero{}, stage{}, tier{}, pressure{};
    std::string policy = "orbit", picks = "first";
    bool allStudies{}, benchmark{};
    int form{};
};

struct Timing
{
    int samples{}, overBudget{};
    double meanUs{}, p50Us{}, p95Us{}, p99Us{}, maxUs{};
};

struct Technique
{
    std::string_view name;
    int rank{}, form{}, damage{};
    bool harmonious{}, evolved{};
};

struct Result
{
    std::uint32_t seed{};
    std::string_view outcome;
    int ticks{}, hp{}, level{}, kills{}, champions{}, trials{}, sites{}, relics{}, peakCrowd{};
    double meanCrowd{};
    std::vector<int> levelTicks, decisionTicks;
    std::vector<Technique> arts;
    std::map<std::string_view, int> inner, gear;
    std::string_view pairing;
    std::optional<int> insight;
    std::optional<Timing> timing;
};

struct Report
{
    Options options;
    int tickRate = TickRate;
    int victories{}, defeats{}, timeouts{};
    std::vector<Result> runs;
};

Input steer(const Combat& f, std::string_view policy)
{
    if (policy == "idle") return {};
    const auto& player = f.player;
    auto move = polar(f.frame * .0085f);
    bool crowded{};
    if (policy == "kite")
    {
        for (const auto& enemy : f.crowd.enemies)
        {
            const auto away = player.position - enemy.position;
            const float distance = away.norm();
            if (distance > 0 && distance < 128)
                move += away * ((128 - distance) / (56 * distance));
            if (distance < 52) crowded = true;
        }
    }
    return {move, player.lastWound && f.frame - player.lastWound == 35, player.held != Counter::Count,
        policy == "kite" && crowded && !player.guardDelay};
}

// Prefer completing a known pair, then improving an existing art. Ties keep card order.
int priority(const Build& build, Choice card)
{
    if (card.gift == Gift::Inner)
    {
        const auto inner = InnerSkill(card.key);
        const auto art = build.partner(inner);
        if (art != Art::Count && build.rank(art) && !build.rank(inner)) return 10 + build.rank(art);
        return build.rank(inner) ? 2 : 1;
    }
    if (card.gift == Gift::Technique)
    {
        const auto art = Art(card.key);
        return 3 + build.rank(art) + (build.rank(build.partner(art)) ? 2 : 0);
    }
    if (card.gift == Gift::Gear)
    {
        const auto gear = Gear(card.key);
        return 2 * (card.ranks - build.worn(slotOf(gear)).rank) + build.pieces(suitOf(gear));
    }
    return 0;
}

Timing summarize(std::vector<double>& samples)
{
    std::ranges::sort(samples);
    const auto count = int(samples.size());
    const auto percentile = [&](int percent) { return samples[(count * percent - 1) / 100]; };
    return {count, int(samples.end() - std::ranges::upper_bound(samples, 1e6 / TickRate)),
        std::accumulate(samples.begin(), samples.end(), 0.) / count,
        percentile(50), percentile(95), percentile(99), samples.back()};
}

Result simulate(const Options& options, const Expedition& start, const Profile& profile,
    const Catalog& catalog, const Techniques& links)
{
    Game game(start, profile.perks, catalog, links);
    const auto& f = game.fight();
    const int limit = options.seconds * TickRate;
    Result result{start.seed};
    std::vector<double> samples;
    if (options.benchmark) samples.reserve(limit);
    while (game.outcome() == Outcome::Playing && f.frame < limit)
    {
        if (const auto& offer = game.offer())
        {
            result.decisionTicks.push_back(f.frame);
            int pick{};
            if (options.picks == "build")
            {
                const auto first = offer->cards.begin();
                const auto best = std::max_element(first, first + offer->count, [&](Choice a, Choice b) {
                    return priority(f.build, a) < priority(f.build, b);
                });
                if (best->gift == Gift::Gear && priority(f.build, *best) < 0)
                {
                    game.passEquipment();
                    continue;
                }
                pick = int(best - first);
            }
            if (options.form && offer->cards[0].gift == Gift::Form) pick = options.form - 1;
            game.choose(pick);
            continue;
        }
        const auto input = steer(f, options.policy);
        const int level = f.player.level;
        if (options.benchmark)
        {
            using Clock = std::chrono::steady_clock;
            const auto before = Clock::now();
            game.tick(input);
            samples.push_back(std::chrono::duration<double, std::micro>(Clock::now() - before).count());
        }
        else game.tick(input);
        if (f.player.level != level) result.levelTicks.push_back(f.frame);
        result.peakCrowd = std::max(result.peakCrowd, int(f.crowd.enemies.size()));
        result.meanCrowd += f.crowd.enemies.size();
    }
    result.outcome = game.outcome() == Outcome::Victory ? "victory" :
        game.outcome() == Outcome::Defeat ? "defeat" : "timeout";
    result.ticks = f.frame;
    result.meanCrowd /= f.frame;
    result.hp = f.player.unit->vitals.hp;
    result.level = f.player.level;
    result.kills = f.record.kills;
    result.champions = f.record.champions;
    result.trials = f.record.trials;
    result.sites = f.record.sites;
    result.relics = f.record.relics;
    for (int i = 0; i < id(Art::Count); ++i)
    {
        const auto art = Art(i);
        if (f.build.rank(art))
            result.arts.push_back({Arts[i].magic, f.build.rank(art), id(f.build.form(art)),
                f.player.damage[i], f.build.harmonious(art), f.build.evolved(art)});
    }
    for (int i = 0; i < id(InnerSkill::Count); ++i)
        if (const auto rank = f.build.rank(InnerSkill(i))) result.inner.emplace(InnerSkills[i].magic, rank);
    for (int i = 0; i < id(Slot::Count); ++i)
        if (const auto piece = f.build.worn(Slot(i))) result.gear.emplace(Equipment[id(piece.gear)].item, piece.rank);
    if (const auto pair = f.build.pairing(); pair != Pairing::Count) result.pairing = Pairings[id(pair)].name;
    if (game.outcome() != Outcome::Playing)
        result.insight = Profile(profile).settle(start, game.outcome(), f.record).total();
    if (options.benchmark) result.timing = summarize(samples);
    return result;
}

int run(int argc, char** argv)
{
    CLI::App app{"Simulate SWARM at 60 Hz without opening a window or writing progress."};
    Options options;
    std::string root = "build/swarm/game", profilePath;
    app.add_option("--data-root", root, "Private SWARM stage")->check(CLI::ExistingDirectory);
    app.add_option("--profile", profilePath, "Read-only starting profile, reset for each run")->check(CLI::ExistingFile);
    app.add_option("--seed", options.seed, "First seed (default 124)");
    app.add_option("--runs", options.runs, "Consecutive seeds")->check(CLI::Range(1, std::numeric_limits<int>::max()));
    app.add_option("--seconds", options.seconds, "Time limit, defaults to boss arrival + 90 seconds")
        ->check(CLI::Range(1, 3600));
    app.add_option("--stage", options.stage, "Stage index")->check(CLI::Range(0, id(Stage::Count)-1));
    app.add_option("--hero", options.hero, "Hero index")->check(CLI::Range(0, id(Hero::Count)-1));
    app.add_option("--tier", options.tier, "Difficulty index")->check(CLI::Range(0, id(Tier::Count)-1));
    auto* pressure = app.add_option("--pressure", options.pressure, "Override purchased spawn rank")
        ->check(CLI::Range(0, PressureMax));
    app.add_option("--policy", options.policy, "Movement, default orbit")->check(CLI::IsMember({"idle","orbit","kite"}));
    app.add_option("--picks", options.picks, "Card selection, default first")->check(CLI::IsMember({"first","build"}));
    app.add_option("--form", options.form, "Choose form 1, 2 or 3 for every art (3 unlocks secrets for this simulation)")
        ->check(CLI::Range(1, 3));
    app.add_flag("--all-studies", options.allStudies, "Enable all character and stage art combinations");
    app.add_flag("--benchmark", options.benchmark, "Warm up and measure game ticks in microseconds");
    CLI11_PARSE(app, argc, argv);

    Profile profile;
    if (!profilePath.empty())
    {
        auto loaded = loadProfile(profilePath);
        if (!loaded) throw std::runtime_error("Invalid SWARM profile");
        profile = *loaded;
    }
    if (!pressure->count()) options.pressure = profile.pressure;
    if (!options.seconds) options.seconds = Stages[options.stage].seconds + 90;
    Expedition start{Hero(options.hero), Stage(options.stage), Tier(options.tier), options.seed,
        profile.selectedPage(), profile.legacy, profile.studies(), options.pressure, profile.achievedCount()};
    if (options.form == id(Form::Hidden)) start.legacy.secrets = (1 << id(Stage::Count)) - 1;
    start.studies.heroes[options.hero] = true;
    start.studies.stages[options.stage] = true;
    if (options.allStudies)
    {
        start.studies.heroes.fill(true);
        start.studies.stages.fill(true);
    }
    const auto roots = chessContentRootsForDataRoot(root);
    const auto content = ChessContentLoader::load({roots.dataRoot, roots.configRoot, Difficulty::Easy,
        [](const ChessDiagnostic& d) {
            if (d.severity == ChessDiagnosticSeverity::Error) std::cerr << d.source << ": " << d.message << '\n';
        }});
    if (!content) throw std::runtime_error("Cannot load SWARM content. Run .\\bootstrap.ps1 -Profile swarm first.");
    const Catalog catalog(*content);
    const auto links = loadTechniques(roots.configRoot / "swarm_effects.yaml", catalog);
    if (options.benchmark)
    {
        auto warmup = options;
        warmup.benchmark = false;
        warmup.seconds = 10;
        simulate(warmup, start, profile, catalog, links);
    }
    Report report{options};
    for (int i = 0; i < options.runs; ++i, ++start.seed)
    {
        auto& result = report.runs.emplace_back(simulate(options, start, profile, catalog, links));
        if (result.outcome == "victory") ++report.victories;
        else if (result.outcome == "defeat") ++report.defeats;
        else ++report.timeouts;
    }
    std::cout << glz::write_json(report).value() << '\n';
    return 0;
}
} // namespace KysChess::Swarm::Sim

int main(int argc, char** argv)
{
    configureConsoleErrorReporting();
    try { return KysChess::Swarm::Sim::run(argc, argv); }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
