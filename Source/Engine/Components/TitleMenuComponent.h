#pragma once

#include <DirectXMath.h>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include "FontTTF.h"
#include "IComponent.h"
#include "Primitive.h"
#include "UIOption.h"

// Renders post-tonemap 2D typewriter text, menu navigation, shared UIOption, and triggers ScreenFadeSystem.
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

        // Font (SDF atlas bakes once at kSdfBaseFontSize; per-section px sizes scale on GPU)
        std::string fontPath{ "Data/Font/AerosoldierBasic-Regular.ttf" };

        // Screen Fade
        bool              fadeInOnPlay{ true };
        float             fadeInDuration{ 1.5f };
        float             fadeOutDuration{ 1.0f };
        DirectX::XMFLOAT4 fadeColor{ 0.0f, 0.0f, 0.0f, 1.0f };

        // Title Prompt Typewriter 
        std::string       pressStartText{ "PRESS ANY BUTTON" };
        DirectX::XMFLOAT2 pressStartPos{ 960.0f, 840.0f };
        float             pressStartFontSize{ 48.0f };
        TextAlign         pressStartAlign{ TextAlign::center };
        float             typeCharsPerSec{ 18.0f };
        float             typeStartDelay{ 0.4f };
        float             pulseSpeed{ 3.0f };
        float             pulseMinAlpha{ 0.35f };
        DirectX::XMFLOAT4 pressStartColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        // Main Menu (Start Game / Options / Exit) — independent px font size per item
        std::array<std::string, static_cast<std::size_t>(MenuItem::count)> menuLabels{
            "START GAME",
            "OPTIONS",
            "EXIT"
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
    static constexpr float kThumbstickThreshold{ 0.5f };
    static constexpr float kSdfBaseFontSize{ 48.0f };
    static constexpr float kPhaseTransitionInputLock{ 0.18f };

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

    void EnsureResourcesInitialized() noexcept;
    void ReloadFont() noexcept;
    void EnterMainMenu() noexcept;
    void ExecuteSelectedMenuItem() noexcept;
    void AnimateMenuVisuals(float dt) noexcept;

    [[nodiscard]] bool IsAnyTitlePromptTriggered() noexcept;
    [[nodiscard]] bool IsAnyTitleInputHeld() const noexcept;
    [[nodiscard]] bool IsUpTriggered() noexcept;
    [[nodiscard]] bool IsDownTriggered() noexcept;
    [[nodiscard]] bool IsConfirmTriggered(bool allowSpace) noexcept;
    [[nodiscard]] bool IsBackTriggered() noexcept;

    Config m_config{};

    // Runtime visual resources
    std::unique_ptr<FontTTF>   m_font{};
    std::unique_ptr<Primitive> m_primitive{};
    std::unique_ptr<UIOption>  m_uiOption{};
    bool m_isInitialized{ false };
    bool m_hasStartedBgm{ false };

    // Runtime state machine
    Phase    m_phase{ Phase::press_start };
    Phase    m_editPreviewPhase{ Phase::main_menu };
    MenuItem m_selectedItem{ MenuItem::start_game };

    TypewriterTrack m_pressStartTrack{};
    std::array<TypewriterTrack, kMenuCount> m_menuTracks{};
    float m_pulseTimer{ 0.0f };

    // Smooth visual tracks
    float m_visualCursorY{ 0.0f };
    bool  m_cursorInitialized{ false };
    std::array<float, kMenuCount> m_itemColorWeights{ 1.0f, 0.0f, 0.0f };

    // Analog stick debounce
    bool m_analogUpWasPressed{ false };
    bool m_analogDownWasPressed{ false };

    // Preventive input latches: blocks held keys across fades/phases and prevents double-tap bleed-through
    bool  m_requireInputRelease{ true };
    float m_phaseInputLockTimer{ 0.0f };
};