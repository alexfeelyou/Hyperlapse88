#pragma once

#include <DirectXMath.h>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "System/Sprite.h"
#include "FontTTF.h"
#include "IComponent.h"

// Controls the loading screen 3D turntable spin, editable progress bar
class LoadingScreenComponent final : public IComponent
{
public:
    enum class TextAlign : std::uint8_t
    {
        left = 0,
        center,
        right
    };

    enum class TargetScene : std::uint8_t
    {
        game = 0,
        title
    };

    struct Config
    {
        // Layering (flushes foreground UIImageComponents <= sortOrder before drawing bar & text)
        std::int32_t sortOrder{ 20 };

        // 3D Model 360-Degree Turntable
        std::string targetModelName{};           // Empty = auto-finds first MeshComponent in scene
        float       spinSpeedDegPerSec{ 90.0f }; // Degrees per second around Y-axis

        // Target Scene Pre-Warm & Frame Budget
        TargetScene targetScene{ TargetScene::game };
        std::string targetScenePath{ "Data/Scenes/Scene_Game.json" };
        float       frameBudgetMs{ 8.0f };

        // Minimum Display Duration & Fade Transition
        float             minDisplayDuration{ 2.2f };
        float             returnToTitleMinDuration{ 2.2f };
        float             fadeOutDuration{ 0.6f };
        float             fadeInDuration{ 0.8f };
        DirectX::XMFLOAT4 fadeColor{ 0.0f, 0.0f, 0.0f, 1.0f };

        // Fonts
        std::string defaultFontPath{ "Data/Font/AerosoldierBasic-Regular.ttf" };

        // Progress Number (0..100)
        std::string       numberFontPath{};
        DirectX::XMFLOAT2 numberPos{ 1260.0f, 240.0f };
        float             numberFontSize{ 40.0f };
        TextAlign         numberAlign{ TextAlign::center };
        DirectX::XMFLOAT4 numberColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        // "LOADING" Label
        std::string       loadingText{ "LOADING" };
        std::string       labelFontPath{};
        DirectX::XMFLOAT2 labelPos{ 1260.0f, 355.0f };
        float             labelFontSize{ 34.0f };
        TextAlign         labelAlign{ TextAlign::center };
        DirectX::XMFLOAT4 labelColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        // Progress Bar 
        std::string       barTrackSpritePath{};
        std::string       barFillSpritePath{};
        DirectX::XMFLOAT2 barCenterPos{ 1260.0f, 305.0f };
        DirectX::XMFLOAT2 barSize{ 520.0f, 36.0f };
        DirectX::XMFLOAT2 barFillPadding{ 0.0f, 0.0f };
        DirectX::XMFLOAT4 barTrackColor{ 0.82f, 0.80f, 0.78f, 0.85f };
        DirectX::XMFLOAT4 barFillColor{ 1.0f, 1.0f, 1.0f, 1.0f };

        // Editor Preview
        float editorPreviewProgress{ 0.24f };
    };

    LoadingScreenComponent();
    ~LoadingScreenComponent() override = default;

    // Runtime transition override used when routing through SceneLoading (e.g., Game -> Title)
    void ApplyTransitionOverride(
        TargetScene target,
        std::string_view scenePath,
        std::optional<float> minDurationOverride = std::nullopt) noexcept;

    void Update(float dt) override;
    void RenderUI(ID3D11DeviceContext* dc, float screenW, float screenH) override;
    void DrawInspector() override;

    [[nodiscard]] const char* GetTypeName() const noexcept override { return "LoadingScreenComponent"; }

    void Serialize(nlohmann::json& outJson) const override;
    void Deserialize(const nlohmann::json& inJson) override;

private:
    static constexpr float kSdfBaseFontSize{ 48.0f };

    enum class PrewarmTaskType : std::uint8_t
    {
        model = 0,
        texture,
        effect,
        audio
    };

    struct PrewarmTask
    {
        PrewarmTaskType type{ PrewarmTaskType::model };
        std::string     path{};
    };

    struct CachedFontEntry
    {
        std::string              path{};
        std::unique_ptr<FontTTF> font{};
    };

    void EnsureResourcesInitialized() noexcept;
    void ReloadFonts() noexcept;
    void ReloadBarSprites() noexcept;
    void BuildPrewarmQueue();
    void StepPrewarmQueue();
    [[nodiscard]] FontTTF* ResolveFont(std::string_view overridePath) const noexcept;
    [[nodiscard]] GameObject* ResolveSpinTarget() const noexcept;
    [[nodiscard]] float GetActiveMinDisplayDuration() const noexcept;

    Config m_config{};

    std::unique_ptr<FontTTF>     m_defaultFont{};
    std::vector<CachedFontEntry> m_fontCache{};
    std::unique_ptr<Sprite>      m_barTrackSprite{};
    std::unique_ptr<Sprite>      m_barFillSprite{};

    // Contiguous DOD task queue for time-sliced SceneGame pre-warming
    std::vector<PrewarmTask> m_prewarmQueue{};
    std::size_t              m_nextTaskIndex{ 0 };
    bool                     m_isPrewarmQueueBuilt{ false };

    // "0".."100" lookup table
    std::array<std::string, 101> m_numberStrings{};

    float m_elapsedTimer{ 0.0f };
    float m_displayedProgress{ 0.0f };
    bool  m_isInitialized{ false };
    bool  m_hasTriggeredTransition{ false };
};