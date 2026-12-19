#ifndef KYS_SRC_ENGINE_H
#define KYS_SRC_ENGINE_H

#include "Color.h"
#include "PointerInput.h"
#include "SpriteAtlas.h"

#include "SDL3/SDL.h"
#include "SDL3_image/SDL_image.h"
#include "SDL3_ttf/SDL_ttf.h"

#include <algorithm>
#include <chrono>
#include <concepts>
#include <functional>
#include <span>
#include <map>
#include <memory>
#include <print>
#include <string>
#include <thread>
#include <unordered_map>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#ifndef M_PI
#define M_PI 3.1415926535897
#endif

// Low-level wrapper layer encapsulating SDL functions.
// Replacing the backend requires reimplementing everything below and redefining all constants and types.

// Each SDL function or struct typically appears once; everything else uses aliases.

using AudioCallback = std::function<void(uint8_t*, int)>;
using Renderer = SDL_Renderer;
using Window = SDL_Window;
using Texture = SDL_Texture;
using Rect = SDL_Rect;
using FRect = SDL_FRect;
using Surface = SDL_Surface;
using PixelFormat = SDL_PixelFormat;
using FPoint = SDL_FPoint;

enum Align
{
    ALIGN_LEFT,
    ALIGN_MIDDLE,
    ALIGN_RIGHT
};

#define WINDOWPOS_CENTERED SDL_WINDOWPOS_CENTERED

// Audio spec type is unused in other files.
using AudioSpec = SDL_AudioSpec;
enum TextureAccess
{
    TEXTUREACCESS_STATIC = SDL_TEXTUREACCESS_STATIC,       /**< Changes rarely, not lockable */
    TEXTUREACCESS_STREAMING = SDL_TEXTUREACCESS_STREAMING, /**< Changes frequently, lockable */
    TEXTUREACCESS_TARGET = SDL_TEXTUREACCESS_TARGET        /**< Texture can be used as a render target */
};

enum BlendMode
{
    BLENDMODE_NONE = SDL_BLENDMODE_NONE,
    BLENDMODE_BLEND = SDL_BLENDMODE_BLEND,
    BLENDMODE_BLEND_PREMULTIPLIED = SDL_BLENDMODE_BLEND_PREMULTIPLIED,
    BLENDMODE_ADD = SDL_BLENDMODE_ADD,
    BLENDMODE_ADD_PREMULTIPLIED = SDL_BLENDMODE_ADD_PREMULTIPLIED,
    BLENDMODE_MOD = SDL_BLENDMODE_MOD,
    BLENDMODE_MUL = SDL_BLENDMODE_MUL,
    BLENDMODE_INVALID = SDL_BLENDMODE_INVALID
};


class Engine
{
public:
    static Engine* getInstance()
    {
        static Engine e;
        return &e;
    }

    // Graphics
    // A non-interactive host can supply a fixed presentation clock and consume
    // the fully composed back buffer, including SDL UI, before the swap.
    struct FrameSink
    {
        int width{}, height{};
        double milliseconds{};
        virtual void present(Renderer* renderer) = 0;
        virtual ~FrameSink() = default;
    };
    static void setFrameSink(FrameSink* sink) { frame_sink_ = sink; }
    static double atmosphereTicks() { return frame_sink_ ? frame_sink_->milliseconds : static_cast<double>(SDL_GetTicks()); }

    int init(void* handle = nullptr, int handle_type = 0, int maximized = 0, const std::string& str = "");

    Window* getWindow() const { return window_; }

    void getWindowSize(int& w, int& h) const { SDL_GetWindowSize(window_, &w, &h); }

    void getWindowMaxSize(int& w, int& h) const { SDL_GetWindowMaximumSize(window_, &w, &h); }

    int getWindowWidth() const;
    int getWindowHeight() const;
    int getMaxTextureSize() const;

    int getUIWidth() const { return ui_w_; }

    int getUIHeight() const { return ui_h_; }

    int getMaxWindowWidth() const { return max_x_ - min_x_; }

    int getMaxWindowHeight() const { return max_y_ - min_y_; }

    void getWindowPosition(int& x, int& y) const { SDL_GetWindowPosition(window_, &x, &y); }

    bool getWindowIsMaximized() const { return SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED; }

    void setWindowIsMaximized(bool b) const;
    void setWindowSize(int w, int h);

    void setUISize(int w, int h);

    void getUISize(int& w, int& h) const
    {
        w = ui_w_;
        h = ui_h_;
    }

    void setWindowPosition(int x, int y) const;

    void setWindowTitle(const std::string& str) const { SDL_SetWindowTitle(window_, str.c_str()); }

    Renderer* getRenderer() const { return renderer_; }
    SpriteAtlas& spriteAtlas() { return sprite_atlas_; }

    bool beginWorldFrame();
    bool canDrawNativeLayer() const;
    void drawNativeLayer(const std::function<void(float, float)>& draw);
    Texture* closeUpTarget();
    void createAssistTexture(const std::string& name, int w, int h);
    void setPresentPosition();
    void commitPresentPosition(const SDL_Event& event);

    //void getPresentSize(int& w, int& h) { w = rect_.w; h = rect_.h; }
    int getPresentWidth() const { return rect_.w; }

    int getPresentHeight() const { return rect_.h; }

    float getDisplayScale() const
    {
        if (ui_w_ == 0)
        {
            return 1.0f;
        }
        return (std::max)(1.0f, float(rect_.w) / ui_w_);
    }

    void getPresentRect(int& x, int& y, int& w, int& h) const
    {
        x = rect_.x;
        y = rect_.y;
        w = rect_.w;
        h = rect_.h;
    }

    Texture* getMainTexture() const { return tex_; }


    static void destroyTexture(Texture* t);

    //void showLogo() { renderTexture(logo_, nullptr, nullptr); }

    void renderPresent();

    double presentedTicks() const { return presented_ticks_; }
    double presentedFps() const { return presented_fps_; }

    void renderClear() const { SDL_RenderClear(renderer_); }

    static void setTextureAlphaMod(Texture* t, uint8_t alpha) { SDL_SetTextureAlphaMod(t, alpha); }

    static void getTextureSize(Texture* t, int& w, int& h)
    {
        float wf{ };
        float hf{ };
        if (!t || !SDL_GetTextureSize(t, &wf, &hf))
        {
            w = 0;
            h = 0;
            return;
        }
        w = static_cast<int>(wf);
        h = static_cast<int>(hf);
    }

    void setRenderTarget(Texture* t) const { SDL_SetRenderTarget(renderer_, t); }

    Texture* getRenderTarget() const { return SDL_GetRenderTarget(renderer_); }

    void resetRenderTarget() const { setRenderTarget(nullptr); }

    static void createWindow() { }

    static void createRenderer() { }

    void renderTexture(Texture* t = nullptr, double angle = 0);
    void renderTexture(Texture* t, int x, int y, int w = 0, int h = 0, double angle = 0, int inPresent = 0);
    void renderTexture(Texture* t, Rect* rect0, Rect* rect1, double angle = 0, int inPresent = 0);
    void renderTexture(Texture* t, Rect* rect0, const std::vector<FPoint>& v, const std::vector<FPoint>& v2);
    void renderTextureMesh(Texture* t, std::span<const FPoint> v, std::span<const FPoint> v2,
        std::span<const Color> colors, std::span<const int> indices);
    void renderTextureMesh(Texture* t, std::span<const FPoint> v, std::span<const FPoint> v2,
        Color color, std::span<const int> indices);
    void renderNormalizedTextureMesh(Texture* texture, std::span<const FPoint> positions,
        std::span<const FPoint> uv, std::span<const int> indices);
    void renderTextureLight(Texture* t, Rect* rect0, Rect* rect1, std::span<const Color> colors,
        std::span<const float> brightness_v = { }, double angle = 0);
    void destroy();

    static constexpr bool supportsDesktopFullscreen()
    {
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
        return false;
#else
        return true;
#endif
    }

    static bool isFullscreenHotkey(const SDL_Event& event)
    {
        return supportsDesktopFullscreen()
            && (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
            && event.key.key == SDLK_F10
            && !(event.key.mod & (SDL_KMOD_SHIFT | SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI));
    }

    bool isFullScreen() const;
    bool setFullscreen(bool enabled);
    void toggleFullscreen();
    Texture* loadImage(const std::string& filename, int as_white = 0, bool trimTransparent = false,
        Rect* alphaBounds = nullptr, Texture** whiteOut = nullptr);
    Texture* loadImageFromMemory(const std::string& content, int as_white = 0, bool trimTransparent = false,
        Rect* alphaBounds = nullptr, Texture** whiteOut = nullptr) const;
    bool setKeepRatio(bool b);
    Texture* transRGBABitmapToTexture(const uint8_t* src, uint32_t color, int w, int h, int stride) const;

    double setRotation(double r);

    void resetWindowPosition();

    void setRatio(double x, double y);

    static void setColor(Texture* tex, Color c);
    void fillColor(Color color, int x, int y, int w, int h, BlendMode blend = BLENDMODE_BLEND) const;
    void drawLine(Color color, FPoint start, FPoint end, BlendMode blend = BLENDMODE_BLEND) const;
    void renderColoredMesh(std::span<const SDL_Vertex> vertices, std::span<const int> indices, BlendMode blend = BLENDMODE_BLEND);
    void renderTexturedGeometry(Texture* texture, std::span<const SDL_Vertex> vertices, std::span<const int> indices);
    void fillRoundedRect(Color color, int x, int y, int w, int h, int radius, BlendMode blend = BLENDMODE_BLEND) const;
    void drawRoundedRect(Color color, int x, int y, int w, int h, int radius, BlendMode blend = BLENDMODE_BLEND) const;
    void drawAnimatedRoundedRect(Color color, int x, int y, int w, int h, int radius, double phase, int dotCount = 2, double dotLength = 0.18, BlendMode blend = BLENDMODE_BLEND) const;

    void setRenderMainTexture() const { setRenderTarget(tex_); }

    void renderMainTextureToWindow();

    static int setTextureBlendMode(Texture* t) { return SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); }

    void resetRenderTimes(int t = 0) { render_times_ = t; }

    int getRenderTimes() const { return render_times_; }

    // Classes other than TextureManager and Font should identify textures by string name to avoid leaks.
    void createRenderedTexture(const std::string& name, int w, int h);
    void destroyTexture(const std::string& name);
    void renderTextureToMain(const std::string& name);

    Texture* getTexture(const std::string& name) { return tex_map_[name]; }

    void setRenderTarget(const std::string& name) { setRenderTarget(tex_map_[name]); }

    // Audio
    void pauseAudio(int pause) const
    {
        if (pause)
        {
            SDL_PauseAudioDevice(audio_device_);
        }
        else
        {
            SDL_ResumeAudioDevice(audio_device_);
        }
    }

    void closeAudio() const { SDL_CloseAudioDevice(audio_device_); }

    static float getMaxVolume() { return 1.0; }

    void mixAudio(uint8_t* dst, const uint8_t* src, uint32_t len, float volume) const;

    void putAudioStreamData(const void* buf, int len) const { SDL_PutAudioStreamData(stream_, buf, len); }

    void clearAudioStream() const { SDL_ClearAudioStream(stream_); }

    void setAudioStreamGain(float g) const { SDL_SetAudioStreamGain(stream_, g); }

    float getAudioStreamGain() const { return SDL_GetAudioStreamGain(stream_); }

    SDL_AudioFormat getAudioFormat() const { return audio_format_; }

    int openAudio(int& freq, int& channels, int& size, int minsize, AudioCallback f);

    void setAudioCallback(AudioCallback cb = nullptr) { audio_callback_ = cb; }

    static void putAudioStreamCallback(void* userdata, SDL_AudioStream* stream, int additional_amount, int total_amount);

    // Events
    static void delay(double t)
    {
#ifdef __EMSCRIPTEN__
        if (t > 0)
        {
            emscripten_sleep((unsigned int)t);
        }
#else
        std::this_thread::sleep_for(std::chrono::nanoseconds(int64_t(t * 1e6)));
#endif
    }

    static double getTicks()
    {
        if (frame_sink_) return frame_sink_->milliseconds;
        static auto start = std::chrono::time_point_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()).time_since_epoch().count();
        return 1e-6 * (std::chrono::time_point_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()).time_since_epoch().count() - start);
    }

    uint64_t tic() { return time_ = static_cast<uint64_t>(getTicks()); }

    void toc()
    {
        if (getTicks() != time_)
        {
            std::print("{}\n", getTicks() - time_);
        }
    }


    static bool checkKeyPress(SDL_Keycode key);

    static bool checkMouseButtonPress(int button)
    {
        return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MASK(button)) != 0;
    }

    class Gamepads
    {
        using Device = std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>;
        std::map<SDL_JoystickID, Device> devices_;
        SDL_Gamepad* active_{};
        double resumeAt_{};

    public:
        void connect(SDL_JoystickID id)
        {
            // Startup enumeration and the first SDL event can share a device.
            if (devices_.contains(id)) return;
            if (auto* pad = SDL_OpenGamepad(id)) devices_.emplace(id, Device(pad, SDL_CloseGamepad));
            else std::print("Unable to open gamepad {}: {}\n", id, SDL_GetError());
        }

        void disconnect(SDL_JoystickID id)
        {
            if (auto removed = devices_.extract(id); removed && active_ == removed.mapped().get())
                active_ = nullptr;
        }

        int input(auto control)
        {
            if (getTicks() < resumeAt_) return 0;
            for (const auto& [id, pad] : devices_)
            {
                int value;
                if constexpr (std::same_as<decltype(control), SDL_GamepadAxis>) value = SDL_GetGamepadAxis(pad.get(), control);
                else value = SDL_GetGamepadButton(pad.get(), control);
                if (!value) continue;
                active_ = pad.get();
                return value;
            }
            return 0;
        }

        void pauseMovement(double ms) { resumeAt_ = getTicks() + ms; }
        void rumble(int low, int high, Uint32 ms) const
        {
            if (active_) SDL_RumbleGamepad(active_, low * 65535 / 100, high * 65535 / 100, ms);
        }
    };
    Gamepads gamepads;

    // UI
    Surface* createTextSurface(const std::string& fontname, const std::string& text, int size, Color c);
    int showMessage(const std::string& content) const;
    struct SquareTextureDraw
    {
        Rect rectangle;
        Color color;
    };
    void renderSquareTextures(std::span<const SquareTextureDraw> draws);

    // Window title
    std::string title_;

    int saveScreen(const char* filename) const;
    int saveTexture(Texture* tex, const char* filename) const;

    // Text input
    void startTextInput() { SDL_StartTextInput(window_); }

    void stopTextInput() { SDL_StopTextInput(window_); }

    void setTextInputArea(int x, int y, int w = 0, int h = 0)
    {
        Rect r = { x, y, w, h };
        SDL_SetTextInputArea(window_, &r, 0);
    }

private:
    Engine();
    inline static FrameSink* frame_sink_{};
    virtual ~Engine();

    bool inited_ = false;
    Window* window_ = nullptr;
    Renderer* renderer_ = nullptr;
    Texture* tex_ = nullptr;
    int requested_world_steps_{};
    bool has_native_layer_{};
    int max_texture_size_{};
    Rect rect_;
    uint64_t present_geometry_revision_{ };
    PresentGeometrySnapshot committed_present_geometry_{ };
    bool keep_ratio_ = true;

    int ui_w_ = 1280, ui_h_ = 720;
    int win_w_, win_h_, min_x_, min_y_, max_x_, max_y_;
    double rotation_ = 0;
    double ratio_x_ = 1, ratio_y_ = 1;

    int render_times_ = 0;
    mutable std::vector<SDL_Vertex> texture_mesh_vertices_;
    std::vector<FPoint> texture_mesh_uv_;
    mutable std::vector<int> square_mesh_indices_;
    mutable std::vector<FRect> rounded_rect_fills_;
    mutable std::vector<FPoint> rounded_rect_points_;
    double presented_ticks_{ };
    double fps_sample_start_{ };
    double presented_fps_{ };
    int fps_sample_frames_{ };

    int window_mode_ = 0;    // 0: window/renderer created internally; 1: provided externally
    bool renderer_self_ = false;
    bool software_renderer_{};

    std::unordered_map<std::string, Texture*> tex_map_;
    std::map<std::pair<std::string, int>, TTF_Font*> font_cache_;
    SpriteAtlas sprite_atlas_;

    static std::unordered_map<Texture*, Color> color_cache_;


    PresentLayoutInput makePresentLayoutInput() const;
    void commitCurrentPresentPosition();
    bool createWorldTargets(int steps);
    void drawWindowBackground(Texture* texture);
    void commitPresentLayout(PresentLayoutInput input);
    void ensureQuadIndices(std::size_t quads) const;

    Texture* createTexture(PixelFormat pix_fmt, TextureAccess a, int w, int h) const;
    Texture* createYUVTexture(int w, int h) const;
    static void updateYUVTexture(Texture* t, uint8_t* data0, int size0, uint8_t* data1, int size1, uint8_t* data2, int size2);
    Texture* createTexture(int w, int h);
    Texture* createRenderedTexture(int w, int h) const;
    Texture* createWorldTarget(int w, int h);
    static void updateTexture(Texture* t, uint8_t* buffer, int pitch);
    static int lockTexture(Texture* t, Rect* r, void** pixel, int* pitch);
    static void unlockTexture(Texture* t);

    SDL_AudioDeviceID audio_device_;
    AudioCallback audio_callback_ = nullptr;
    SDL_AudioFormat audio_format_ = SDL_AUDIO_F32LE;
    AudioSpec audio_spec_;
    SDL_AudioStream* stream_ = nullptr;

    uint64_t time_;

    Texture* square_ = nullptr;

    Texture* createRectTexture(int w, int h, int style) const;
};

struct Prop
{
    SDL_PropertiesID id_;

    Prop() { id_ = SDL_CreateProperties(); }

    ~Prop() { SDL_DestroyProperties(id_); }

    SDL_PropertiesID id() { return id_; }

    bool set(const char* name, void* value) { return SDL_SetPointerProperty(id_, name, value); }

    bool set(const char* name, const char* value) { return SDL_SetStringProperty(id_, name, value); }

    bool set(const char* name, int64_t value) { return SDL_SetNumberProperty(id_, name, value); }

    bool set(const char* name, int value) { return SDL_SetNumberProperty(id_, name, value); }

    bool set(const char* name, float value) { return SDL_SetFloatProperty(id_, name, value); }

    bool set(const char* name, bool value) { return SDL_SetBooleanProperty(id_, name, value); }
};

struct DisableStream
{
    DisableStream(FILE* f)
    {
        f_ = f;
        setvbuf(f, buf_, _IOFBF, BUFSIZ);
    }

    ~DisableStream()
    {
        memset(buf_, 0, BUFSIZ);
        setvbuf(f_, nullptr, _IONBF, 0);
    }

    void clear() { memset(buf_, 0, BUFSIZ); }

private:
    char buf_[BUFSIZ] = { 0 };
    FILE* f_;
};

#endif // KYS_SRC_ENGINE_H
