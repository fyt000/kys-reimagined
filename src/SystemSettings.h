#ifndef KYS_SRC_SYSTEM_SETTINGS_H
#define KYS_SRC_SYSTEM_SETTINGS_H

#include <string>

struct SystemSettingsData
{
    bool operator==(const SystemSettingsData&) const = default;
    bool positionSwapEnabled = true;
    int musicVolume = 51;
    int soundVolume = 15;
    bool manualCamera = false;
    int battleSpeed = 1;
    bool simplifiedChinese = true;
    bool showBattleLog = true;
    bool paperBattleView = false;
    bool battleFogOfWar = true;
    bool swarmScreenShake = true;
    bool debugLatencyLog = false;
    bool borderlessFullscreen = false;
    bool preparationGuideSeen = false;
    bool preparationSingleClick = false;
    bool preBattleTapAnywhere = false;
    bool acrylicPanels = true;
    int panelBlur = 50;
    int panelTransparency = 38;
};

class SystemSettings
{
public:
    static SystemSettings* getInstance()
    {
        static SystemSettings settings;
        return &settings;
    }

    // While the menu is open all changes, including the global fullscreen hotkey, are previews.
    class Preview
    {
    public:
        explicit Preview(SystemSettings& owner);
        ~Preview();
        Preview(const Preview&) = delete;
        Preview& operator=(const Preview&) = delete;

        SystemSettingsData& data() { return owner_.data_; }
        void apply() { owner_.applyRuntime(); }
        void commit() { save_ = true; }

    private:
        SystemSettings& owner_;
        SystemSettingsData original_;
        bool save_{};
    };

    const SystemSettingsData& data() const { return data_; }

    SystemSettingsData snapshot() const { return data_; }

    void load();
    void save() const;
    void update(const SystemSettingsData& data, bool persist = true);

    bool positionSwapEnabled() const { return data_.positionSwapEnabled; }

    void setPositionSwapEnabled(bool value);
    void setBorderlessFullscreen(bool value, bool persist = true);

    static std::string filename();

private:
    SystemSettings() = default;

    static void clamp(SystemSettingsData& data);
    void applyRuntime();

    SystemSettingsData data_;
    bool previewing_{};
};

#endif // KYS_SRC_SYSTEM_SETTINGS_H
