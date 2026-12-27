// Developer entry point. The Python host owns file naming, FFmpeg and publication.
#include "Application.h"
#include "Audio.h"
#include "BattleSceneHades.h"
#include "ChessApplicationSessionHost.h"
#include "ChessBattleOverview.h"
#include "ChessGuiSessionAdapter.h"
#include "ChessPvp.h"
#include "ChessReplayHash.h"
#include "ChessReplayJournal.h"
#include "ChessSelectionScreen.h"
#include "ChessStandaloneBattle.h"
#include "ChessSubSceneCatalog.h"
#include "ConsoleErrorReporting.h"
#include "Engine.h"
#include "FighterEditor.h"
#include "GameUtil.h"
#include "Save.h"
#include "ScenePreloader.h"
#include "SubScene.h"
#include "SystemSettings.h"
#include "TitleScene.h"
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <boost/scope/scope_exit.hpp>
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <numbers>
#include <cmath>
#include <stdexcept>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

// Reuse the real formation renderer and its hit targets without advancing a battle.
struct StudioFighterPreview
{
    static void place(BattleSceneHades& scene, const YAML::Node& job, int index, const BattleSceneHades::Framing& frame)
    {
        std::vector<BattleSceneHades::PreviewFighter> poses;
        for (const auto& pose : job["poses"][index])
        {
            const auto fighterId = pose["fighter"].as<int>();
            const bool before = job["baseline"].as<bool>();
            std::optional<float> impact;
            if (pose["impactFrom"]) impact = pose["impactFrom"].as<float>();
            if (before && !impact)
                TextureManager::getInstance()->getTextureGroup(std::format("fight/fight{:03}", fighterId))->info_.fighterPoses.clear();
            poses.push_back({fighterId, pose["facing"].as<int>(), pose["style"].as<int>(-1), pose["frame"].as<int>(0),
                pose["x"].as<float>(), pose["y"].as<float>(), impact, before, pose["impactStep"].as<int>(2)});
        }
        scene.previewFighters(frame, poses);
    }

    static void record(const BattleSceneHades& scene, YAML::Node report)
    {
        YAML::Node boxes(YAML::NodeType::Sequence);
        for (const auto& [id, rect] : scene.pieceHitTargets())
            boxes.push_back(std::array<float, 5>{float(id), rect.x, rect.y, rect.w, rect.h});
        report["boxes"].push_back(boxes);
    }
};

namespace
{
using namespace KysChess;
using Frame = BattleSceneHades::Framing;
using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

// Reserve the inherited pipe for frames before SDL or the game writes any diagnostics.
File framePipe()
{
#ifdef _WIN32
    int fd = _dup(_fileno(stdout));
    if (fd < 0 || _dup2(_fileno(stderr), _fileno(stdout)) < 0 || _setmode(fd, _O_BINARY) < 0)
        throw std::runtime_error("Cannot redirect frame stream");
    return File(_fdopen(fd, "wb"), std::fclose);
#else
    int fd = dup(STDOUT_FILENO);
    if (fd < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
        throw std::runtime_error("Cannot redirect frame stream");
    return File(fdopen(fd, "wb"), std::fclose);
#endif
}

void restore(const YAML::Node& job)
{
    auto& host = ChessApplicationSessionHost::instance();
    const auto payload = FileUtil::readFileToString(job["save"].as<std::string>());
    ChessCheckpointError error;
    const auto save = parseChessSavePayload(payload, error);
    if (!save) throw std::runtime_error(std::string(chessCheckpointErrorDescription(error)));
    const auto& checkpoint = save->checkpoint;
    const auto difficulty = host.checkpointDifficulty(checkpoint);
    if (!difficulty) throw std::runtime_error("Invalid save difficulty");
    auto content = host.contentFor(*difficulty);
    std::unique_ptr<ChessGameSession> game;
    if (job["opponent"])
    {
        const auto team = [&](const std::string& data) {
            auto result = ChessPvpSaveVerifier::verify(content, data);
            if (!result.valid) throw std::runtime_error(result.message);
            return std::move(result.composition);
        };
        auto local = team(payload);
        auto opponent = team(FileUtil::readFileToString(job["opponent"].as<std::string>()));
        auto request = offlinePvpRequest(local, opponent, checkpoint.state.options, job["seed"].as<std::uint32_t>());
        std::string message;
        auto build = ChessStandaloneBattle::prepare(content, request, message);
        if (!build) throw std::runtime_error(message);
        game = std::move(*build).createSession();
    }
    else
    {
        auto audit = ChessReplayVerifier::audit(content, checkpoint.replay);
        if (!audit.verification.valid) throw std::runtime_error(audit.verification.message);
        const auto& verified = *audit.reconstructedSession;
        if (!verified.isStableDecisionBoundary() || verified.state() != checkpoint.state
            || verified.random().state() != checkpoint.random
            || chessStateHash(verified.state(), verified.random()) != checkpoint.snapshotHash)
            throw std::runtime_error("Checkpoint does not match the verified replay");
        // Verification discards presentation frames. Restore a playable session exactly as the game does.
        error = host.prepareRestore(checkpoint, game);
        if (error != ChessCheckpointError::None) throw std::runtime_error(std::string(chessCheckpointErrorDescription(error)));
    }
    if (!Save::getInstance()->prepareChessMode()) throw std::runtime_error("Missing submap data");
    host.commitRestore(std::move(game));
}

void prepareBattle(ChessGameSession& game, const YAML::Node& job)
{
    auto submit = [&](ChessAction action) {
        const auto result = game.beginAction(action);
        if (!result.accepted) throw std::runtime_error(result.description);
    };
    if (game.state().phase == ChessSessionPhase::Management)
        submit({.type = ChessActionType::PrepareBattle});
    if (game.state().phase != ChessSessionPhase::BattlePreparation || !game.state().preparedBattle)
        throw std::runtime_error("Expected a deployable team or a prepared battle");
    const auto legal = game.legalActions();
    auto choice = std::ranges::find(legal, ChessActionType::ChooseMap, &ChessLegalActionDescriptor::type);
    if (choice != legal.end())
        submit({.type = ChessActionType::ChooseMap, .mapId = job["map"].as<int>(choice->candidateIds.front())});
    else if (job["map"] && game.state().preparedBattle->chosenMapId != job["map"].as<int>())
        throw std::runtime_error("This battle does not offer the requested map");
}

struct Recorder final : Engine::FrameSink
{
    const YAML::Node job;
    const std::string scene;
    const int count;
    const bool paper;
    FILE* pipe;
    UiSession* session{};
    const BattleAssetPreparation* preparation{};
    UiSdlDriver driver;
    YAML::Node report;
    std::vector<Frame> camera;
    std::vector<YAML::Node> events;
    size_t nextEvent{};
    int frame{}, loading{};
    bool held{}, finished{};
    float x{}, y{};

    Recorder(YAML::Node config, FILE* output) :
        job(config), scene(job["scene"].as<std::string>()), count(job["frames"].as<int>()),
        paper(job["view"].as<std::string>() == "paper"), pipe(output)
    {
        width = job["width"].as<int>();
        height = width * 9 / 16;
        milliseconds = 1000;
        const auto hud = job["hud"].as<std::string>();
        Frame framing;
        framing.hud = hud == "full" ? Frame::Hud::Full : hud == "bars" ? Frame::Hud::Bars : Frame::Hud::None;
        for (auto row : job["camera"])
        {
            framing.center = Pointf{row[0].as<float>(), row[1].as<float>()};
            if (row.size() == 5)
                framing.lens = BattleScenePaperRenderer::Lens{row[2].as<float>(), row[3].as<float>(),
                    row[4].as<float>() * std::numbers::pi_v<float> / 180};
            camera.push_back(framing);
        }
        if (camera.empty()) camera.push_back(framing);
        for (auto row : job["events"]) events.push_back(row);
        report["sounds"] = YAML::Node(YAML::NodeType::Sequence);
    }

    void input(const YAML::Node& row)
    {
        const auto action = row[1].as<std::string>();
        SDL_Event event{};
        event.common.timestamp = timeNs();
        if (action == "key")
        {
            const auto name = row[2].as<std::string>();
            const bool shift = name == "Shift+Tab";
            event.key.key = shift ? SDLK_TAB : SDL_GetKeyFromName(name.c_str());
            if (!event.key.key) throw std::runtime_error("Unknown key " + name);
            event.key.mod = shift ? SDL_KMOD_SHIFT : SDL_KMOD_NONE;
            for (bool down : {true, false})
            {
                event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                event.key.down = down;
                driver.enqueueEvent(*session, event);
            }
            return;
        }
        const auto nx = row[2].as<float>() * width / 1280;
        const auto ny = row[3].as<float>() * height / 720;
        if (action.starts_with("wheel-"))
        {
            event.type = SDL_EVENT_MOUSE_WHEEL;
            event.wheel.mouse_x = nx;
            event.wheel.mouse_y = ny;
            event.wheel.y = action == "wheel-up" ? 1.f : -1.f;
        }
        else if (action == "move")
        {
            event.type = SDL_EVENT_MOUSE_MOTION;
            event.motion.state = held ? SDL_BUTTON_LMASK : 0;
            event.motion.x = nx;
            event.motion.y = ny;
            event.motion.xrel = nx - x;
            event.motion.yrel = ny - y;
        }
        else
        {
            held = action == "down";
            event.type = held ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.button = SDL_BUTTON_LEFT;
            event.button.down = held;
            event.button.clicks = 1;
            event.button.x = nx;
            event.button.y = ny;
        }
        x = nx;
        y = ny;
        driver.enqueueEvent(*session, event);
    }

    std::uint64_t timeNs() const { return static_cast<std::uint64_t>(milliseconds * 1e6); }

    bool ready(Widget* owner) const
    {
        if (scene == "fighter-editor") return owner;
        if (scene == "title") return owner && !dynamic_cast<TitleScene*>(owner);
        if (scene == "hub") return dynamic_cast<SubScene*>(owner);
        if (scene == "shop") return dynamic_cast<ChessPreparationScreen*>(owner);
        if (scene == "reward") return dynamic_cast<ChessSelectionScreen*>(owner);
        if (scene == "formation") return preparation && preparation->ready(BattleOverviewAction::Start);
        return dynamic_cast<BattleSceneHades*>(owner);
    }

    void present(Renderer* renderer) override
    {
        if (!session || frame >= count) return;
        auto* owner = session->inputOwner();
        if (!frame && !ready(owner))
        {
            if (++loading > 3600) throw std::runtime_error("Timed out waiting for " + scene);
            return;
        }
        auto* battle = dynamic_cast<BattleSceneHades*>(owner);
        if (battle && battle->paperView() != paper) throw std::runtime_error("Requested view unavailable");
        if (battle && scene == "fighters") StudioFighterPreview::record(*battle, report);
        using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
        Surface pixels(SDL_RenderReadPixels(renderer, nullptr), SDL_DestroySurface);
        if (!pixels) throw std::runtime_error(SDL_GetError());
        if (pixels->w != width || pixels->h != height) throw std::runtime_error("Unexpected SDL output size");
        if (pixels->format != SDL_PIXELFORMAT_BGRA32 && pixels->format != SDL_PIXELFORMAT_BGRX32)
            pixels.reset(SDL_ConvertSurface(pixels.get(), SDL_PIXELFORMAT_BGRA32));
        if (!pixels) throw std::runtime_error(SDL_GetError());
        for (int row = 0; row < height; ++row)
        {
            auto* data = static_cast<char*>(pixels->pixels) + row * pixels->pitch;
            if (std::fwrite(data, 4, width, pipe) != static_cast<size_t>(width))
                throw std::runtime_error("Frame stream closed");
        }
        ++frame;
        milliseconds = 1000 + frame * 1000.0 / 60;
        if (battle && scene == "fighters" && frame < count)
            StudioFighterPreview::place(*battle, job, frame, camera.at(frame));
        else if (battle && frame < camera.size()) battle->setFraming(camera[frame]);
        while (nextEvent < events.size() && events[nextEvent][0].as<int>() == frame)
            input(events[nextEvent++]);
    }

    UiTask<void> play()
    {
        UiFlow ui(*session);
        if (scene == "fighter-editor")
            co_return co_await runFighterEditor(*session, job["fighter"].as<int>(), "calibration");
        if (scene == "title")
        {
            // Keep asynchronous icon publication out of the comparison.
            ScenePreloader::LoadQueue icons;
            for (auto group : {"chess-preparation", "chess-talents"})
                icons.addTextureGroup(group, group, ScenePreloader::LoadPolicy::Required);
            icons.flushAtlas();
            co_await icons.run();
            if (!icons.complete()) throw std::runtime_error(icons.failedAsset());
            TitleScene title;
            co_return co_await title.run(ui);
        }
        auto& game = applicationChessSession();
        if (scene == "battle" || scene == "offline" || scene == "formation" || scene == "fighters")
        {
            prepareBattle(game, job);
            const auto& prepared = *game.state().preparedBattle;
            report["map"] = prepared.chosenMapId;
            report["battle_seed"] = prepared.battleSeed;
            BattleAssetPreparation assets(game, scene != "formation");
            preparation = &assets;
            boost::scope::scope_exit clear([this] { preparation = nullptr; });
            BattleSceneHades battle(game);
            if (scene == "fighters")
            {
                if (camera.size() != count || job["poses"].size() != count || !camera.front().center)
                    throw std::runtime_error("Fighter preview requires a camera and poses per frame");
                co_await assets.run(ui, game, battle);
                StudioFighterPreview::place(battle, job, 0, camera.front());
                co_await ui.run(battle);
                co_return;
            }
            battle.setFraming(camera.front());
            co_await battle.run(ui, assets);
            finished = battle.completedSceneRun();
            report["battle_digest"] = chessSha256Hex(game.state().lastBattleDigest);
            report["battle_end_frame"] = game.state().lastBattleEndFrame;
        }
        else
        {
            SubScene location;
            report["hub"] = location.getMapId();
            location.showControls(job["hud"].as<std::string>() == "full");
            location.onOpen({});
            if (scene == "shop" || scene == "reward")
            {
                const auto phase = scene == "shop" ? ChessSessionPhase::Management : ChessSessionPhase::RewardChoice;
                if (game.state().phase != phase) throw std::runtime_error("Checkpoint does not match " + scene);
                location.onOpen([&](UiFlow flow) -> UiTask<void> {
                    ChessGuiSessionAdapter controller(game);
                    co_await controller.showContextMenu(flow);
                });
            }
            else if (job["pose"].as<std::string>() == "table")
            {
                const auto* hub = findChessHubScene(location.getMapId());
                const auto guest = hub->goGuestPos(), table = hub->goTablePos();
                location.setManViewPosition(guest.x, guest.y);
                location.setTowards(Scene::calTowards(guest.x, guest.y, table.x, table.y));
            }
            auto world = ui.gameFlow(location);
            co_await world.runGame(location.run(world));
        }
    }

    UiTask<void> waitForExit() { co_await session->waitForCloseRequest(); }

    void run()
    {
        auto callbacks = driver.driver();
        callbacks.inputTime = [this] { return timeNs(); };
        callbacks.fixedStep = true;
        UiSession ui(std::move(callbacks));
        session = &ui;
        Audio::getInstance()->onBattleSound = [&](BattleAudio kind, int id, int volume) {
            if (frame >= count) return;
            YAML::Node cue;
            cue["frame"] = frame;
            cue["kind"] = kind == BattleAudio::Attack ? "attack" : "effect";
            cue["id"] = id;
            cue["volume"] = volume;
            report["sounds"].push_back(cue);
        };
        ui.start(play(), waitForExit());
        while (frame < count && ui.iterate()) {}
        ui.stop();
        session = nullptr;
        const bool untilEnd = job["until_end"].as<bool>();
        if (untilEnd && !finished)
            throw std::runtime_error("Battle exceeded the frame limit");
        if (!untilEnd && frame != count)
            throw std::runtime_error(std::format("Scene ended at frame {} of {}", frame, count));
        if (std::fflush(pipe)) throw std::runtime_error("Cannot flush frame stream");
        report["version"] = GameUtil::VERSION();
        report["frames"] = frame;
        if (scene != "title" && scene != "fighter-editor") reportGame();
        report["renderer"] = SDL_GetRendererName(Engine::getInstance()->getRenderer());
        std::ofstream metadata("report.yaml");
        metadata << report;
        if (!metadata) throw std::runtime_error("Cannot write capture metadata");
    }

    void reportGame()
    {
        auto& game = applicationChessSession();
        report["decisions"] = game.journal().decisions().size();
        if (scene == "reward")
        {
            report["rewards"] = YAML::Node(YAML::NodeType::Sequence);
            for (const auto& decision : game.journal().decisions())
                if (decision.action.type == ChessActionType::ChooseReward)
                    report["rewards"].push_back(decision.action.rewardId);
        }
        report["roster"] = game.state().roster.size();
        report["formation"] = game.state().formationSlots;
        if (scene == "formation" && game.state().preparedBattle)
            report["swaps"] = game.state().preparedBattle->formationSwaps;
    }
};
}

int main(int argc, char** argv)
{
    configureConsoleErrorReporting();
    try
    {
        if (argc != 2 || std::string_view(argv[1]) != "--pipe")
            throw std::runtime_error("Use python -m tools studio capture to run this host");
        auto pipe = framePipe();
        if (!pipe) throw std::runtime_error("Cannot open frame stream");
        std::ifstream config("job.json");
        Recorder take(YAML::Load(config), pipe.get());
        GameUtil::PATH() = take.job["data"].as<std::string>() + "/";
        GameUtil::saveDirectoryOverride = "save/";
        SDL_SetMainReady();
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        Engine::setFrameSink(&take);
        boost::scope::scope_exit releaseSink([] { Engine::setFrameSink(nullptr); });
        Application app;
        app.config();
        auto* engine = Engine::getInstance();
        engine->setUISize(1280, 720);
        if (engine->init(nullptr, 0, 0, app.renderer_) != 0) throw std::runtime_error(SDL_GetError());
        SDL_SetRenderVSync(engine->getRenderer(), 0);
        boost::scope::scope_exit releaseAudio([] {
            auto* audio = Audio::getInstance();
            audio->onBattleSound = {};
            audio->shutdown();
        });
        SystemSettingsData prefs;
        prefs.musicVolume = 0;
        prefs.paperBattleView = take.paper;
        prefs.battleFogOfWar = take.job["fog"].as<bool>();
        prefs.preparationGuideSeen = true;
        prefs.simplifiedChinese = take.job["simplified"].as<bool>();
        SystemSettings::getInstance()->update(prefs, false);
        if (take.scene != "title" && take.scene != "fighter-editor") restore(take.job);
        take.run();
        return 0;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "Capture failed: %s\n", e.what());
        return 1;
    }
}
