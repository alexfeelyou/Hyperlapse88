#pragma once

#include <cstdint>
#include <d3d11.h>
#include <DirectXMath.h>
#include <string>
#include <string_view>
#include <wrl/client.h>
#include "IComponent.h"

// Universal 2D screen-space image component for Title Backgrounds, Logos, and HUD overlays.
class UIImageComponent final : public IComponent
{
public:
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
        bottom_right,
        stretch_full
    };

    UIImageComponent() = default;
    ~UIImageComponent() override = default;

    void RenderUI(ID3D11DeviceContext* dc, float screenW, float screenH) override;
    void DrawInspector() override;

    [[nodiscard]] const char* GetTypeName() const noexcept override { return "UIImageComponent"; }

    void Serialize(nlohmann::json& outJson) const override;
    void Deserialize(const nlohmann::json& inJson) override;

    // Loads and caches the texture via AssetManager; returns true on success.
    bool setTexturePath(std::string_view path) noexcept;
    void setSortOrder(std::int32_t order) noexcept { m_sortOrder = order; }
    void setAnchorPreset(AnchorPreset preset) noexcept { m_anchor = preset; }

    [[nodiscard]] std::int32_t GetSortOrder() const noexcept { return m_sortOrder; }
    [[nodiscard]] const std::string& GetTexturePath() const noexcept { return m_texturePath; }

private:
    static inline constexpr float kReferenceWidth{ 1920.0f };
    static inline constexpr float kReferenceHeight{ 1080.0f };

    void QueryNativeTextureSize() noexcept;

    std::string                                      m_texturePath{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv{};
    DirectX::XMFLOAT2                                m_nativeSize{ 512.0f, 512.0f };

    AnchorPreset      m_anchor{ AnchorPreset::center };
    DirectX::XMFLOAT2 m_offsetPx{ 0.0f, 0.0f };          // Offset in 1920x1080 reference pixels
    DirectX::XMFLOAT2 m_sizePx{ 512.0f, 512.0f };        // Size in 1920x1080 reference pixels
    DirectX::XMFLOAT2 m_pivot{ 0.5f, 0.5f };             // Normalized pivot [0..1]
    DirectX::XMFLOAT4 m_uvRect{ 0.0f, 0.0f, 1.0f, 1.0f };
    DirectX::XMFLOAT4 m_color{ 1.0f, 1.0f, 1.0f, 1.0f };
    float             m_rotationDeg{ 0.0f };
    std::int32_t      m_sortOrder{ 0 };                  // 0 = Background, 10+ = Overlays/Logos
    bool              m_preserveAspect{ true };
    bool              m_visible{ true };
};