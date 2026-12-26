#include "SystemSettings.h"

#include "Audio.h"
#include "Engine.h"
#include "Font.h"
#include "GameUtil.h"
#include "FileUtil.h"

#include <cassert>
#include <format>
#include <glaze/json.hpp>

namespace
{

constexpr auto kSystemSettingsWriteOptions = glz::opts{.prettify = true};
constexpr auto kSystemSettingsReadOptions = glz::opts{.error_on_unknown_keys = false};
bool readSettingsJson(const std::string& path, SystemSettingsData& data)
{
    if (!FileUtil::fileExist(path))
    {
        return false;
    }

    auto payload = FileUtil::readFileToString(path);
    if (payload.empty())
    {
        return false;
    }

    return !glz::read<kSystemSettingsReadOptions>(data, payload);
}

bool writeSettingsJson(const std::string& path, const SystemSettingsData& data)
{
    std::string payload;
    if (const auto result = glz::write<kSystemSettingsWriteOptions>(data, payload); result)
    {
        return false;
    }

    FileUtil::makePath(FileUtil::getParentPath(path));
    return FileUtil::writeStringToFile(payload, path) > 0;
}

}

std::string SystemSettings::filename()
{
#ifdef __EMSCRIPTEN__
    return "/persist/setting.json";
#else
    return GameUtil::saveDirectory() + "setting.json";
#endif
}

void SystemSettings::clamp(SystemSettingsData& data)
{
    data.musicVolume = GameUtil::limit(data.musicVolume, 0, 100);
    data.soundVolume = GameUtil::limit(data.soundVolume, 0, 100);
    data.battleSpeed = GameUtil::limit(data.battleSpeed, 0, 2);
    data.panelBlur = GameUtil::limit(data.panelBlur, 0, 100);
    data.panelTransparency = GameUtil::limit(data.panelTransparency, 0, 100);
}

void SystemSettings::applyRuntime()
{
    auto* engine = Engine::getInstance();
    // Settings load before the window exists; apply desktop fullscreen after initialization.
    if (Engine::supportsDesktopFullscreen() && engine->getWindow())
    {
        if (!engine->setFullscreen(data_.borderlessFullscreen))
        {
            data_.borderlessFullscreen = engine->isFullScreen();
        }
    }

    auto* audio = Audio::getInstance();
    audio->setVolume(data_.musicVolume);
    audio->setVolumeWav(data_.soundVolume);

    auto* font = Font::getInstance();
    if (font->isSimplified() != data_.simplifiedChinese)
    {
        font->setSimplified(data_.simplifiedChinese ? 1 : 0);
        font->clearBuffer();
    }
    else
    {
        font->setSimplified(data_.simplifiedChinese ? 1 : 0);
    }
}

void SystemSettings::load()
{
    data_ = {};

    std::string path = filename();
    FileUtil::makePath(FileUtil::getParentPath(path));

#ifdef SDL_PLATFORM_IOS
    if (!FileUtil::fileExist(path)) path = GameUtil::PATH() + "config/default-setting.json";
#endif
    readSettingsJson(path, data_);

    clamp(data_);
    applyRuntime();
}

void SystemSettings::save() const
{
    std::string path = filename();
    FileUtil::makePath(FileUtil::getParentPath(path));

    if (!writeSettingsJson(path, data_))
    {
        return;
    }

    GameUtil::syncPersistentStorage();
}

SystemSettings::Preview::Preview(SystemSettings& owner) : owner_(owner), original_(owner.data_)
{
    assert(!owner_.previewing_);
    owner_.previewing_ = true;
}

SystemSettings::Preview::~Preview()
{
    owner_.previewing_ = false;
    if (save_) owner_.save();
    else owner_.update(original_, false);
}

void SystemSettings::update(const SystemSettingsData& data, bool persist)
{
    data_ = data;
    clamp(data_);
    applyRuntime();
    if (persist && !previewing_)
    {
        save();
    }
}

void SystemSettings::setPositionSwapEnabled(bool value)
{
    if (data_.positionSwapEnabled == value)
    {
        return;
    }

    auto updated = data_;
    updated.positionSwapEnabled = value;
    update(updated);
}

void SystemSettings::setBorderlessFullscreen(bool value, bool persist)
{
    auto updated = data_;
    updated.borderlessFullscreen = value;
    update(updated, persist);
}
