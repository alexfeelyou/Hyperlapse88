#include <algorithm>
#include <filesystem>
#include <imgui.h>
#include "System/AssetManager.h"
#include "System/Graphics.h"
#include "ComponentRegistry.h"
#include "UI2DBatcher.h"
#include "UIImageComponent.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

REGISTER_COMPONENT(UIImageComponent)

namespace
{
    [[nodiscard]] std::string OpenImageFileDialog() noexcept
    {
        char filename[MAX_PATH]{ "" };
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "Image Files (*.png;*.dds;*.tga;*.jpg;*.jpeg)\0*.png;*.dds;*.tga;*.jpg;*.jpeg\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = filename;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

        if (!GetOpenFileNameA(&ofn))
        {
            return {};
        }

        // Convert to a relative path when inside the project directory for scene JSON.
        std::error_code ec{};
        const std::filesystem::path absPath{ filename };
        const std::filesystem::path relPath{ std::filesystem::relative(absPath, std::filesystem::current_path(ec), ec) };
        if (!ec && !relPath.empty() && relPath.native().find(L"..") != 0)
        {
            return relPath.generic_string();
        }
        return absPath.generic_string();
    }

    [[nodiscard]] DirectX::XMFLOAT2 GetAnchorNormalized(UIImageComponent::AnchorPreset preset) noexcept
    {
        switch (preset)
        {
        case UIImageComponent::AnchorPreset::top_left:      return { 0.0f, 0.0f };
        case UIImageComponent::AnchorPreset::top_center:    return { 0.5f, 0.0f };
        case UIImageComponent::AnchorPreset::top_right:     return { 1.0f, 0.0f };
        case UIImageComponent::AnchorPreset::center_left:   return { 0.0f, 0.5f };
        case UIImageComponent::AnchorPreset::center:        return { 0.5f, 0.5f };
        case UIImageComponent::AnchorPreset::center_right:  return { 1.0f, 0.5f };
        case UIImageComponent::AnchorPreset::bottom_left:   return { 0.0f, 1.0f };
        case UIImageComponent::AnchorPreset::bottom_center: return { 0.5f, 1.0f };
        case UIImageComponent::AnchorPreset::bottom_right:  return { 1.0f, 1.0f };
        case UIImageComponent::AnchorPreset::stretch_full:  return { 0.5f, 0.5f };
        }
        return { 0.5f, 0.5f };
    }
}

bool UIImageComponent::setTexturePath(std::string_view path) noexcept
{
    m_texturePath = std::string{ path };
    if (m_texturePath.empty())
    {
        m_srv.Reset();
        return false;
    }

    auto* const device{ Graphics::Instance().GetDevice() };
    m_srv = Engine::System::AssetManager::Instance().GetOrLoadTexture(device, m_texturePath);
    if (!m_srv)
    {
        return false;
    }

    QueryNativeTextureSize();
    return true;
}

void UIImageComponent::QueryNativeTextureSize() noexcept
{
    if (!m_srv)
    {
        return;
    }

    Microsoft::WRL::ComPtr<ID3D11Resource> resource{};
    m_srv->GetResource(resource.GetAddressOf());

    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex2D{};
    if (resource && SUCCEEDED(resource.As(&tex2D)))
    {
        D3D11_TEXTURE2D_DESC desc{};
        tex2D->GetDesc(&desc);
        m_nativeSize = {
            static_cast<float>((std::max)(1u, desc.Width)),
            static_cast<float>((std::max)(1u, desc.Height))
        };
    }
}

void UIImageComponent::RenderUI(ID3D11DeviceContext* /*dc*/, float screenW, float screenH)
{
    if (!m_visible || !m_srv || screenW <= 0.0f || screenH <= 0.0f)
    {
        return;
    }

    Engine::Graphics::UIDrawCommand cmd{};
    cmd.srv = m_srv.Get();
    cmd.uvRect = m_uvRect;
    cmd.color = m_color;
    cmd.rotationDeg = m_rotationDeg;
    cmd.sortOrder = m_sortOrder;

    if (m_anchor == AnchorPreset::stretch_full)
    {
        cmd.positionPx = { screenW * 0.5f, screenH * 0.5f };
        cmd.pivot = { 0.5f, 0.5f };

        if (m_preserveAspect && m_nativeSize.y > 0.0f)
        {
            // Fills the viewport with zero black bars while preserving image proportions.
            const float scale{ (std::max)(screenW / m_nativeSize.x, screenH / m_nativeSize.y) };
            cmd.sizePx = { m_nativeSize.x * scale, m_nativeSize.y * scale };
        }
        else
        {
            cmd.sizePx = { screenW, screenH };
        }
    }
    else
    {
        const float scaleX{ screenW / kReferenceWidth };
        const float scaleY{ screenH / kReferenceHeight };
        const float uniformScale{ (std::min)(scaleX, scaleY) };
        const DirectX::XMFLOAT2 anchorNorm{ GetAnchorNormalized(m_anchor) };

        cmd.pivot = m_pivot;
        cmd.positionPx = {
            anchorNorm.x * screenW + m_offsetPx.x * uniformScale,
            anchorNorm.y * screenH + m_offsetPx.y * uniformScale
        };
        cmd.sizePx = {
            m_sizePx.x * uniformScale,
            m_sizePx.y * uniformScale
        };
    }

    Engine::Graphics::UI2DBatcher::Instance().Submit(cmd);
}

void UIImageComponent::DrawInspector()
{
    ImGui::Checkbox("Visible", &m_visible);
    ImGui::DragInt("Sort Order (Z-Layer)", &m_sortOrder, 1.0f, -1000, 1000);

    ImGui::Separator();
    ImGui::TextDisabled("TEXTURE (CACHED VIA ASSETMANAGER)");
    ImGui::TextWrapped("%s", m_texturePath.empty() ? "<None>" : m_texturePath.c_str());

    if (ImGui::Button("Browse Image..."))
    {
        const std::string chosen{ OpenImageFileDialog() };
        if (!chosen.empty() && setTexturePath(chosen))
        {
            // Auto-adopt native pixel dimensions when loading a new image.
            m_sizePx = m_nativeSize;
        }
    }

    if (m_srv)
    {
        ImGui::SameLine();
        if (ImGui::Button("Use Native Size"))
        {
            m_sizePx = m_nativeSize;
        }

        // Compact aspect-correct thumbnail preview inside the Inspector
        constexpr float previewMaxW{ 180.0f };
        const float aspect{ m_nativeSize.x / (std::max)(1.0f, m_nativeSize.y) };
        const ImVec2 previewSize{ previewMaxW, (std::min)(120.0f, previewMaxW / (std::max)(0.1f, aspect)) };
        ImGui::Image(reinterpret_cast<ImTextureID>(m_srv.Get()), previewSize);
    }

    ImGui::Separator();
    ImGui::TextDisabled("LAYOUT (1920x1080 REFERENCE SPACE)");

    static constexpr const char* kAnchorLabels[]
    {
        "Top Left", "Top Center", "Top Right",
        "Center Left", "Center", "Center Right",
        "Bottom Left", "Bottom Center", "Bottom Right",
        "Stretch Fullscreen (Background)"
    };

    int anchorIdx{ static_cast<int>(m_anchor) };
    if (ImGui::Combo("Anchor Preset", &anchorIdx, kAnchorLabels, static_cast<int>(std::size(kAnchorLabels))))
    {
        m_anchor = static_cast<AnchorPreset>(anchorIdx);
    }

    if (m_anchor == AnchorPreset::stretch_full)
    {
        ImGui::Checkbox("Preserve Aspect Ratio (Cover Fit)", &m_preserveAspect);
    }
    else
    {
        ImGui::DragFloat2("Offset (px)", &m_offsetPx.x, 1.0f);
        if (ImGui::DragFloat2("Size (px)", &m_sizePx.x, 1.0f, 1.0f, 8192.0f))
        {
            m_sizePx.x = (std::max)(1.0f, m_sizePx.x);
            m_sizePx.y = (std::max)(1.0f, m_sizePx.y);
        }
        ImGui::SliderFloat2("Pivot", &m_pivot.x, 0.0f, 1.0f);
    }

    ImGui::DragFloat("Rotation (deg)", &m_rotationDeg, 0.5f, -360.0f, 360.0f);
    ImGui::ColorEdit4("Tint & Opacity", &m_color.x);
    ImGui::DragFloat4("UV Rect (u0,v0,u1,v1)", &m_uvRect.x, 0.01f, 0.0f, 1.0f);
}

void UIImageComponent::Serialize(nlohmann::json& outJson) const
{
    outJson["texturePath"] = m_texturePath;
    outJson["anchor"] = static_cast<int>(m_anchor);
    outJson["offsetPx"] = { m_offsetPx.x, m_offsetPx.y };
    outJson["sizePx"] = { m_sizePx.x, m_sizePx.y };
    outJson["pivot"] = { m_pivot.x, m_pivot.y };
    outJson["uvRect"] = { m_uvRect.x, m_uvRect.y, m_uvRect.z, m_uvRect.w };
    outJson["color"] = { m_color.x, m_color.y, m_color.z, m_color.w };
    outJson["rotationDeg"] = m_rotationDeg;
    outJson["sortOrder"] = m_sortOrder;
    outJson["preserveAspect"] = m_preserveAspect;
    outJson["visible"] = m_visible;
}

void UIImageComponent::Deserialize(const nlohmann::json& inJson)
{
    m_anchor = static_cast<AnchorPreset>(inJson.value("anchor", static_cast<int>(AnchorPreset::center)));
    m_rotationDeg = inJson.value("rotationDeg", 0.0f);
    m_sortOrder = inJson.value("sortOrder", 0);
    m_preserveAspect = inJson.value("preserveAspect", true);
    m_visible = inJson.value("visible", true);

    if (inJson.contains("offsetPx") && inJson["offsetPx"].is_array() && inJson["offsetPx"].size() == 2)
    {
        m_offsetPx = { inJson["offsetPx"][0], inJson["offsetPx"][1] };
    }
    if (inJson.contains("sizePx") && inJson["sizePx"].is_array() && inJson["sizePx"].size() == 2)
    {
        m_sizePx = { inJson["sizePx"][0], inJson["sizePx"][1] };
    }
    if (inJson.contains("pivot") && inJson["pivot"].is_array() && inJson["pivot"].size() == 2)
    {
        m_pivot = { inJson["pivot"][0], inJson["pivot"][1] };
    }
    if (inJson.contains("uvRect") && inJson["uvRect"].is_array() && inJson["uvRect"].size() == 4)
    {
        m_uvRect = { inJson["uvRect"][0], inJson["uvRect"][1], inJson["uvRect"][2], inJson["uvRect"][3] };
    }
    if (inJson.contains("color") && inJson["color"].is_array() && inJson["color"].size() == 4)
    {
        m_color = { inJson["color"][0], inJson["color"][1], inJson["color"][2], inJson["color"][3] };
    }

    const std::string loadedPath{ inJson.value("texturePath", "") };
    if (!loadedPath.empty())
    {
        setTexturePath(loadedPath);
    }
    else
    {
        m_texturePath.clear();
        m_srv.Reset();
    }
}