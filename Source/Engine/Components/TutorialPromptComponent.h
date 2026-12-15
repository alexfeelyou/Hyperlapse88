#pragma once

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <DirectXMath.h>
#include <json.hpp>
#include <string>
#include <string_view>
#include <wrl/client.h>
#include "System/Input.h"
#include "System/LocalizationManager.h"
#include "IComponent.h"

class FontTTF;
class Primitive;

class TutorialPromptComponent final : public IComponent
{
public:
    enum class TriggerMode : std::uint8_t
    {
        physics_volume = 0, // Uses sibling StaticMeshColliderComponent (TriggerVolume)
        proximity_sphere,   // Lightweight distance check around GameObject transform
        always_active       // HUD prompt
    };

    enum class AnchorPreset : std::uint8_t
    {
        top_left = 0,
        top_center,
        top_right,
        center_left,
        center,
        center_right, 
        bottom_left,
        bottom_center,
        bottom_right
    };

    TutorialPromptComponent() noexcept = default;
    ~TutorialPromptComponent() override;

    TutorialPromptComponent(const TutorialPromptComponent&) = delete;
    TutorialPromptComponent& operator=(const TutorialPromptComponent&) = delete;

    void OnAttach(GameObject* owner) noexcept override;
    void OnEnable() noexcept override;
    void OnDisable() noexcept override;
    void Update(float dt) override;
    void DrawGizmo(const GizmoContext& ctx) noexcept override;
    void DrawInspector() override;

    void Serialize(nlohmann::json& outJson) const override;
    void Deserialize(const nlohmann::json& inJson) override;

    [[nodiscard]] const char* GetTypeName() const noexcept override { return "TutorialPromptComponent"; }

    // Called by TutorialPromptManager during post-tonemap 2D HUD pass
    void RenderPrompt(
        ID3D11DeviceContext* dc,
        Primitive* primitive,
        float screenW,
        float screenH,
        float fadeAlpha,
        InputDevice liveDevice,
        Language liveLanguage,
        bool isEditPreview);

    // State Accessors for TutorialPromptManager
    [[nodiscard]] TriggerMode GetTriggerMode() const noexcept { return m_triggerMode; }
    [[nodiscard]] bool IsStayWhileInside() const noexcept { return m_stayWhileInside; }
    [[nodiscard]] float GetDisplayDuration() const noexcept { return m_displayDuration; }
    [[nodiscard]] float GetFadeSpeed() const noexcept { return m_fadeSpeed; }
    [[nodiscard]] bool IsEditorPreviewEnabled() const noexcept { return m_editorPreview; }

private:
    enum class SegmentKind : std::uint8_t
    {
        text = 0,
        icon
    };

    struct LayoutSegment
    {
        SegmentKind kind{ SegmentKind::text };
        std::size_t byteStart{ 0 };
        std::size_t byteLength{ 0 };
        float       widthRefPx{ 0.0f };
    };

    static inline constexpr std::size_t kMaxSegments{ 8 };
    static inline constexpr float       kReferenceWidth{ 1920.0f };
    static inline constexpr float       kReferenceHeight{ 1080.0f };

    void SyncWithManager() noexcept;
    void ConfigureTriggerCollider() noexcept;
    bool LoadSpriteAsset(std::string_view path, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& outSrv, DirectX::XMFLOAT2& outSize) noexcept;
    void RebuildLayoutCache(FontTTF* activeFont, std::string_view activeText, float fontSizePx) noexcept;

    // Trigger & Behavior Settings
    TriggerMode m_triggerMode{ TriggerMode::physics_volume };
    float       m_proximityRadius{ 4.0f };
    bool        m_stayWhileInside{ true };
    float       m_displayDuration{ 3.5f };
    float       m_fadeSpeed{ 10.0f };
    bool        m_oneShot{ false };
    bool        m_showGizmo{ true };
    bool        m_editorPreview{ true };

    // Localized Prompt Strings ("{ICON}" marks where the active Keyboard/Controller sprite appears)
    std::string m_englishText{ "{ICON} Sprint" };
    std::string m_japaneseText{ "{ICON} ダッシュ" };

    // Dual Font Configuration (Separate English & Japanese TTF + sizing)
    std::string m_englishFontPath{ "Data/Font/AerosoldierBasic-Regular.ttf" };
    float       m_englishFontSizePx{ 28.0f };
    float       m_englishBaselineOffsetY{ 0.0f };

    std::string m_japaneseFontPath{ "Data/Font/YuseiMagic-Regular.ttf" };
    float       m_japaneseFontSizePx{ 26.0f };
    float       m_japaneseBaselineOffsetY{ 0.0f };

    // Input Device Sprites (Keyboard and Gamepad Controller)
    std::string m_keyboardSpritePath{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_keyboardSrv{};
    DirectX::XMFLOAT2 m_keyboardNativeSize{ 48.0f, 48.0f };

    std::string m_controllerSpritePath{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_controllerSrv{};
    DirectX::XMFLOAT2 m_controllerNativeSize{ 48.0f, 48.0f };

    DirectX::XMFLOAT2 m_iconSizePx{ 34.0f, 34.0f };
    float             m_iconTextGapPx{ 10.0f };
    float             m_iconOffsetY{ 0.0f };

    // Screen-Space Layout (1920x1080 Reference Space)
    AnchorPreset      m_anchor{ AnchorPreset::center_right };
    DirectX::XMFLOAT2 m_offsetPx{ -340.0f, 40.0f };
    std::int32_t      m_sortOrder{ 50 };

    // Overlay Style (Slash + Optional Sprite Override)
    bool              m_showBackdrop{ true };
    DirectX::XMFLOAT4 m_backdropColor{ 0.04f, 0.04f, 0.05f, 0.86f };    // Customizable base color & alpha
    DirectX::XMFLOAT4 m_shadowColor{ 0.0f, 0.0f, 0.0f, 0.45f };         // Drop shadow
    DirectX::XMFLOAT4 m_accentSlashColor{ 1.0f, 0.42f, 0.0f, 0.95f };   // Slash
    DirectX::XMFLOAT2 m_paddingPx{ 22.0f, 12.0f };
    float             m_skewAngleDeg{ -14.0f };
    float             m_taperJaggednessPx{ 12.0f };
    float             m_accentThicknessPx{ 3.5f };

    std::string m_customBackdropSpritePath{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_customBackdropSrv{};
    DirectX::XMFLOAT2 m_customBackdropNativeSize{ 256.0f, 64.0f };

    // Editor-Only Preview Overrides
    Language    m_previewLanguage{ Language::japanese };
    InputDevice m_previewDevice{ InputDevice::Gamepad };

    // Pre-Computed Layout Cache 
    std::array<LayoutSegment, kMaxSegments> m_segments{};
    std::size_t m_segmentCount{ 0 };
    float       m_cachedContentWidthRefPx{ 0.0f };
    float       m_cachedContentHeightRefPx{ 34.0f };
    Language    m_cachedLayoutLanguage{ Language::count };
    float       m_cachedLayoutFontSize{ -1.0f };
    float       m_cachedLayoutIconWidth{ -1.0f };
    float       m_cachedLayoutIconGap{ -1.0f };
    bool        m_layoutDirty{ true };
};