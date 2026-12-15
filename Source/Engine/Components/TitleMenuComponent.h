#pragma once

#include <DirectXMath.h>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "System/Sprite.h"
#include "FontTTF.h"
#include "IComponent.h"
#include "Primitive.h"

// Renders post-tonemap 2D typewriter text, menu navigation, inline typewriter options with sprite sliders, and ScreenFadeSystem transitions.
class TitleMenuComponent final : public IComponent
{
public:
    enum class Phase : std::uint8_t
    {
        press_start = 0,
        main_menu,
        options_open,
        transitioning
    };

    enum class MenuItem : std::uint8_t
    {
        start_game = 0,
        options,
        exit_game,
        count
    };

    enum class OptionItem : std::uint8_t
    {
        music = 0,
        sfx,
        language,
        back,
        count
    };

    enum class TextAlign : std::uint8_t
    {
        left = 0,
        center,
        right
    };

    // Flat POD configuration serialized directly into Scene Title
    struct Config
    {
        // Render Layer (flushes UIImageComponents with sortOrder <= this value before drawing menu text)
        std::int32_t sortOrder{ 20 };

        // Default / Fallback Font (used whenever a section's override font path is empty)
        std::string fontPath{ "Data/Font/AerosoldierBasic-Regular.ttf" };

        // Screen Fade
        bool              fadeInOnPlay{ true };
        float             fadeInDuration{ 1.5f };
        float             fadeOutDuration{ 1.0f };
        DirectX::XMFLOAT4 fadeColor{ 0.0f, 0.0f, 0.0f, 1.0f };

        // Title Prompt Typewriter 
        std::string       pressStartText{ "PRESS ANY BUTTON" };
        std::string       pressStartFontPath{};
        DirectX::XMFLOAT2 pressStartPos{ 960.0f, 840.0f };
        float             pressStartFontSize{ 48.0f };
        TextAlign         pressStartAlign{ TextAlign::center };
        float             typeCharsPerSec{ 18.0f };
        float             typeStartDelay{ 0.4f };
        float             pulseSpeed{ 3.0f };
        float             pulseMinAlpha{ 0.35f };
        DirectX::XMFLOAT4 pressStartColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        // Main Menu (Start Game / Options / Exit) — independent font path & px size per item
        std::array<std::string, static_cast<std::size_t>(MenuItem::count)> menuLabels{
            "START GAME",
            "OPTIONS",
            "EXIT"
        };
        std::array<std::string, static_cast<std::size_t>(MenuItem::count)> menuItemFontPaths{
            "",
            "",
            ""
        };
        std::array<float, static_cast<std::size_t>(MenuItem::count)> menuItemFontSizes{
            42.0f,
            42.0f,
            42.0f
        };
        DirectX::XMFLOAT2 menuAnchorPos{ 960.0f, 760.0f };
        TextAlign         menuAlign{ TextAlign::center };
        float             menuItemSpacing{ 56.0f };
        float             menuStaggerDelay{ 0.12f };
        DirectX::XMFLOAT4 normalColor{ 0.72f, 0.72f, 0.72f, 1.0f };
        DirectX::XMFLOAT4 selectedColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        // Options Menu (Typewriter Text + Sprite Sliders + Primitive Accents)
        std::string       optionsHeaderText{ "OPTIONS" };
        std::string       optionsHeaderFontPath{};
        DirectX::XMFLOAT2 optionsHeaderPos{ 960.0f, 520.0f };
        float             optionsHeaderFontSize{ 52.0f };
        TextAlign         optionsHeaderAlign{ TextAlign::center };
        DirectX::XMFLOAT4 optionsHeaderColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        std::array<std::string, static_cast<std::size_t>(OptionItem::count)> optionLabels{
            "MUSIC",
            "SOUND EFFECTS",
            "LANGUAGE",
            "BACK"
        };
        std::string       optionsLabelFontPath{};
        std::string       optionsValueFontPath{};
        DirectX::XMFLOAT2 optionsAnchorPos{ 620.0f, 620.0f };
        float             optionsItemFontSize{ 40.0f };
        float             optionsValueFontSize{ 40.0f };
        TextAlign         optionsLabelAlign{ TextAlign::left };
        float             optionsRowSpacing{ 68.0f };

        // Slider Sprites
        std::string       sliderTrackSpritePath{};
        std::string       sliderFillSpritePath{};
        std::string       sliderKnobSpritePath{};
        float             sliderOffsetX{ 340.0f };
        float             sliderOffsetY{ -14.0f };
        float             sliderWidth{ 320.0f };
        float             sliderHeight{ 10.0f };
        float             knobWidth{ 16.0f };
        float             knobHeight{ 28.0f };
        float             sliderValueGapX{ 24.0f };
        DirectX::XMFLOAT4 sliderTrackColor{ 0.28f, 0.28f, 0.28f, 0.90f };
        DirectX::XMFLOAT4 sliderFillColor{ 1.0f, 1.0f, 1.0f, 1.0f };
        DirectX::XMFLOAT4 sliderKnobNormalColor{ 0.72f, 0.72f, 0.72f, 1.0f };
        DirectX::XMFLOAT4 sliderKnobSelectedColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        // Primitive UI Accents (directly editable in GUI)
        bool              showOptionsDivider{ true };
        DirectX::XMFLOAT2 optionsDividerOffset{ 0.0f, 22.0f };
        DirectX::XMFLOAT2 optionsDividerSize{ 680.0f, 3.0f };
        DirectX::XMFLOAT4 optionsDividerColor{ 1.0f, 1.0f, 1.0f, 0.65f };

        // Selection Cursor Triangle
        bool              showCursor{ true };
        float             cursorOffsetX{ 28.0f };
        float             cursorSize{ 14.0f };
        float             cursorSmoothSpeed{ 16.0f };
        float             colorSmoothSpeed{ 12.0f };

        // Optional Audio Paths (empty = silent, no error)
        std::string bgmPath{};
        float       bgmVolume{ 0.25f };
        std::string typeSfxPath{};
        std::string moveSfxPath{};
        std::string confirmSfxPath{};
        float       sfxVolume{ 0.5f };
    };

    TitleMenuComponent();
    ~TitleMenuComponent() override = default;

    void Update(float dt) override;
    void RenderUI(ID3D11DeviceContext* dc, float screenW, float screenH) override;
    void DrawInspector() override;

    [[nodiscard]] const char* GetTypeName() const noexcept override { return "TitleMenuComponent"; }

    void Serialize(nlohmann::json& outJson) const override;
    void Deserialize(const nlohmann::json& inJson) override;

    // Resets typewriter and menu state 
    void ResetSequence(bool triggerFadeIn) noexcept;

private:
    static constexpr std::size_t kMenuCount{ static_cast<std::size_t>(MenuItem::count) };
    static constexpr std::size_t kOptionCount{ static_cast<std::size_t>(OptionItem::count) };
    static constexpr std::size_t kSliderRowCount{ 2 };
    static constexpr float kThumbstickThreshold{ 0.5f };
    static constexpr float kSdfBaseFontSize{ 48.0f };
    static constexpr float kPhaseTransitionInputLock{ 0.18f };
    static constexpr float kSliderHoldInitialDelay{ 0.28f };
    static constexpr float kSliderHoldRepeatRate{ 0.035f };

    struct TypewriterTrack
    {
        float       elapsed{ 0.0f };
        std::size_t revealedChars{ 0 };
        std::size_t totalChars{ 0 };

        void Reset(std::size_t charCount) noexcept
        {
            elapsed = 0.0f;
            revealedChars = 0;
            totalChars = charCount;
        }

        [[nodiscard]] bool IsComplete() const noexcept { return revealedChars >= totalChars; }
    };

    struct CachedFontEntry
    {
        std::string              path{};
        std::unique_ptr<FontTTF> font{};
    };

    void EnsureResourcesInitialized() noexcept;
    void ReloadFonts() noexcept;
    [[nodiscard]] FontTTF* ResolveFont(std::string_view overridePath) const noexcept;
    void ReloadSliderSprites() noexcept;
    void EnterMainMenu(bool restartTypewriter) noexcept;
    void EnterOptionsMenu() noexcept;
    void ExecuteSelectedMenuItem() noexcept;
    void AnimateMenuVisuals(float dt) noexcept;
    void AnimateOptionsVisuals(float dt) noexcept;

    [[nodiscard]] bool IsAnyTitlePromptTriggered() noexcept;
    [[nodiscard]] bool IsAnyTitleInputHeld() const noexcept;
    [[nodiscard]] bool IsUpTriggered() noexcept;
    [[nodiscard]] bool IsDownTriggered() noexcept;
    [[nodiscard]] int  GetHorizontalSliderStep(float dt) noexcept;
    [[nodiscard]] bool IsConfirmTriggered(bool allowSpace) noexcept;
    [[nodiscard]] bool IsBackTriggered() noexcept;

    Config m_config{};

    // Runtime visual resources 
    std::unique_ptr<FontTTF>     m_defaultFont{};
    std::vector<CachedFontEntry> m_fontCache{};
    std::unique_ptr<Primitive>   m_primitive{};
    std::unique_ptr<Sprite>      m_sliderTrackSprite{};
    std::unique_ptr<Sprite>      m_sliderFillSprite{};
    std::unique_ptr<Sprite>      m_sliderKnobSprite{};
    bool m_isInitialized{ false };
    bool m_hasStartedBgm{ false };

    // Runtime state machine
    Phase      m_phase{ Phase::press_start };
    Phase      m_editPreviewPhase{ Phase::main_menu };
    MenuItem   m_selectedItem{ MenuItem::start_game };
    OptionItem m_selectedOption{ OptionItem::music };

    // Typewriter tracks
    TypewriterTrack m_pressStartTrack{};
    std::array<TypewriterTrack, kMenuCount>   m_menuTracks{};
    TypewriterTrack m_optionsHeaderTrack{};
    std::array<TypewriterTrack, kOptionCount> m_optionTracks{};
    float m_pulseTimer{ 0.0f };

    // Pre-cached volume state & zero-allocation string lookup table ("0".."100")
    std::array<int, kSliderRowCount>    m_optionVolumes{ 50, 50 };
    std::array<std::string, 101>        m_volumeStrings{};
    float m_sliderHoldTimer{ 0.0f };

    // Smooth visual tracks
    float m_visualCursorY{ 0.0f };
    bool  m_cursorInitialized{ false };
    std::array<float, kMenuCount>   m_itemColorWeights{ 1.0f, 0.0f, 0.0f };
    std::array<float, kOptionCount> m_optionColorWeights{ 1.0f, 0.0f, 0.0f, 0.0f };

    // Analog stick debounce
    bool m_analogUpWasPressed{ false };
    bool m_analogDownWasPressed{ false };
    bool m_analogLeftWasPressed{ false };
    bool m_analogRightWasPressed{ false };

    // Preventive input latches: blocks held keys across fades/phases and prevents double-tap bleed-through
    bool  m_requireInputRelease{ true };
    float m_phaseInputLockTimer{ 0.0f };
};