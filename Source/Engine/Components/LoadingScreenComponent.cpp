#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <imgui.h>
#include "System/Graphics.h"
#include "ComponentRegistry.h"
#include "EditorManager.h"
#include "GameObject.h"
#include "LoadingScreenComponent.h"
#include "MeshComponent.h"
#include "SceneGame.h"
#include "ScreenFadeSystem.h"
#include "UI2DBatcher.h"
#include "UIResizedWindow.h"

REGISTER_COMPONENT(LoadingScreenComponent)

namespace
{
    bool InputStdString(const char* label, std::string& value)
    {
        char buffer[256]{};
        strncpy_s(buffer, sizeof(buffer), value.c_str(), _TRUNCATE);
        if (ImGui::InputText(label, buffer, sizeof(buffer)))
        {
            value = buffer;
            return true;
        }
        return false;
    }

    [[nodiscard]] constexpr float ComputeAlignedX(
        float anchorX,
        float textWidth,
        LoadingScreenComponent::TextAlign align) noexcept
    {
        switch (align)
        {
        case LoadingScreenComponent::TextAlign::center:
            return anchorX - (textWidth * 0.5f);
        case LoadingScreenComponent::TextAlign::right:
            return anchorX - textWidth;
        case LoadingScreenComponent::TextAlign::left:
        default:
            return anchorX;
        }
    }

    [[nodiscard]] std::unique_ptr<Sprite> CreateSafeSprite(ID3D11Device* device, const std::string& path) noexcept
    {
        if (!device) return nullptr;
        if (!path.empty())
        {
            std::error_code ec{};
            if (std::filesystem::is_regular_file(path, ec))
            {
                return std::make_unique<Sprite>(device, path.c_str());
            }
        }
        return std::make_unique<Sprite>(device, nullptr);
    }

    [[nodiscard]] GameObject* FindObjectRecursive(GameObject* node, std::string_view targetName, bool requireMesh) noexcept
    {
        if (!node) return nullptr;

        if (!targetName.empty())
        {
            if (node->GetName() == targetName) return node;
        }
        else if (requireMesh && node->GetComponent<MeshComponent>() != nullptr)
        {
            return node;
        }

        for (const auto& child : node->GetChildren())
        {
            if (auto* const found{ FindObjectRecursive(child.get(), targetName, requireMesh) })
            {
                return found;
            }
        }
        return nullptr;
    }
}

LoadingScreenComponent::LoadingScreenComponent()
{
    for (std::size_t i{ 0 }; i < m_numberStrings.size(); ++i)
    {
        char buf[8]{};
        std::snprintf(buf, sizeof(buf), "%zu", i);
        m_numberStrings[i] = buf;
    }
}

void LoadingScreenComponent::EnsureResourcesInitialized() noexcept
{
    if (m_isInitialized) return;

    auto* const device{ Graphics::Instance().GetDevice() };
    if (!device) return;

    ReloadFonts();
    ReloadBarSprites();
    m_isInitialized = true;
}

void LoadingScreenComponent::ReloadFonts() noexcept
{
    auto tryLoadFont = [](const std::string& path) noexcept -> std::unique_ptr<FontTTF>
        {
            if (path.empty()) return nullptr;
            std::error_code ec{};
            if (!std::filesystem::is_regular_file(path, ec)) return nullptr;

            auto font{ std::make_unique<FontTTF>() };
            if (!font->Initialize(path, kSdfBaseFontSize)) return nullptr;
            return font;
        };

    if (auto loadedDefault{ tryLoadFont(m_config.defaultFontPath) })
    {
        m_defaultFont = std::move(loadedDefault);
    }

    m_fontCache.clear();
    m_fontCache.reserve(2);

    auto cacheOverride = [&](const std::string& path) noexcept
        {
            if (path.empty() || path == m_config.defaultFontPath) return;
            for (const auto& entry : m_fontCache)
            {
                if (entry.path == path) return;
            }
            if (auto loaded{ tryLoadFont(path) })
            {
                m_fontCache.push_back(CachedFontEntry{ path, std::move(loaded) });
            }
        };

    cacheOverride(m_config.numberFontPath);
    cacheOverride(m_config.labelFontPath);
}

void LoadingScreenComponent::ReloadBarSprites() noexcept
{
    auto* const device{ Graphics::Instance().GetDevice() };
    if (!device) return;

    m_barTrackSprite = CreateSafeSprite(device, m_config.barTrackSpritePath);
    m_barFillSprite = CreateSafeSprite(device, m_config.barFillSpritePath);
}

FontTTF* LoadingScreenComponent::ResolveFont(std::string_view overridePath) const noexcept
{
    if (!overridePath.empty())
    {
        for (const auto& entry : m_fontCache)
        {
            if (entry.path == overridePath && entry.font)
            {
                return entry.font.get();
            }
        }
    }
    return m_defaultFont.get();
}

GameObject* LoadingScreenComponent::ResolveSpinTarget() const noexcept
{
    if (!m_owner) return nullptr;

    GameObject* root{ m_owner };
    while (root->GetParent() != nullptr)
    {
        root = root->GetParent();
    }

    return FindObjectRecursive(root, m_config.targetModelName, m_config.targetModelName.empty());
}

void LoadingScreenComponent::Update(float dt)
{
    EnsureResourcesInitialized();

    if (EditorManager::Instance().GetEditorMode() != EditorMode::Play)
    {
        return;
    }

    // Rotate the 3D character continuously around Y (360-degree turntable)
    if (auto* const target{ ResolveSpinTarget() })
    {
        float nextYaw{ std::fmod(target->transform.rotation.y + (m_config.spinSpeedDegPerSec * dt), 360.0f) };
        if (nextYaw < 0.0f) nextYaw += 360.0f;
        target->transform.rotation.y = nextYaw;
    }

    m_elapsedTimer += dt;
    const float minDur{ (std::max)(0.1f, m_config.minDisplayDuration) };
    const float rawRatio{ std::clamp(m_elapsedTimer / minDur, 0.0f, 1.0f) };

    // Smooth ease-out curve so progress bar glides naturally from 0 to 100
    const float easedTarget{ 1.0f - ((1.0f - rawRatio) * (1.0f - rawRatio)) };
    m_displayedProgress = std::clamp(easedTarget, 0.0f, 1.0f);

    if (!m_hasTriggeredTransition && rawRatio >= 1.0f && !ScreenFadeSystem::Instance().IsBlockingInput())
    {
        m_hasTriggeredTransition = true;
        m_displayedProgress = 1.0f;

        ScreenFadeSystem::Instance().TransitionToScene(
            m_config.fadeOutDuration,
            m_config.fadeInDuration,
            m_config.fadeColor,
            []() { return std::make_unique<SceneGame>(); }
        );
    }
}

void LoadingScreenComponent::RenderUI(ID3D11DeviceContext* dc, float screenW, float screenH)
{
    EnsureResourcesInitialized();
    if (!dc || !m_defaultFont || screenW <= 0.0f || screenH <= 0.0f) return;

    const bool isEditPreview{ EditorManager::Instance().GetEditorMode() != EditorMode::Play };
    const float progress{ std::clamp(isEditPreview ? m_config.editorPreviewProgress : m_displayedProgress, 0.0f, 1.0f) };

    const float scaleX{ screenW / UI::s_baseWidth };
    const float scaleY{ screenH / UI::s_baseHeight };
    const float uniformScale{ (std::min)(scaleX, scaleY) };

    // Flush any foreground overlays below sortOrder before drawing bar & text
    Engine::Graphics::UI2DBatcher::Instance().FlushUpTo(dc, screenW, screenH, m_config.sortOrder);

    auto* const rs{ Graphics::Instance().GetRenderState() };
    dc->OMSetDepthStencilState(rs->GetDepthStencilState(DepthState::NoTestNoWrite), 0);

    // Progress Bar Track & Fill
    const float trackW{ m_config.barSize.x * scaleX };
    const float trackH{ m_config.barSize.y * scaleY };
    const float trackX{ (m_config.barCenterPos.x * scaleX) - (trackW * 0.5f) };
    const float trackY{ (m_config.barCenterPos.y * scaleY) - (trackH * 0.5f) };

    if (m_barTrackSprite)
    {
        m_barTrackSprite->Render(
            dc, trackX, trackY, 0.0f, trackW, trackH, 0.0f,
            m_config.barTrackColor.x, m_config.barTrackColor.y,
            m_config.barTrackColor.z, m_config.barTrackColor.w
        );
    }

    if (m_barFillSprite && progress > 0.001f)
    {
        const float padX{ m_config.barFillPadding.x * scaleX };
        const float padY{ m_config.barFillPadding.y * scaleY };
        const float innerW{ (std::max)(0.0f, trackW - (padX * 2.0f)) };
        const float innerH{ (std::max)(0.0f, trackH - (padY * 2.0f)) };

        m_barFillSprite->Render(
            dc,
            trackX + padX,
            trackY + padY,
            0.0f,
            innerW * progress,
            innerH,
            0.0f,
            m_config.barFillColor.x, m_config.barFillColor.y,
            m_config.barFillColor.z, m_config.barFillColor.w
        );
    }

    // Progress Number (0..100 without '%' sign)
    {
        const int pctInt{ std::clamp(static_cast<int>(std::lround(progress * 100.0f)), 0, 100) };
        const std::string_view numText{ m_numberStrings[static_cast<std::size_t>(pctInt)] };

        FontTTF* const numFont{ ResolveFont(m_config.numberFontPath) };
        const float basePx{ (std::max)(1.0f, numFont->GetBaseFontSize()) };
        const float targetPx{ (std::max)(8.0f, m_config.numberFontSize) };
        const float textScale{ (targetPx / basePx) * uniformScale };

        const DirectX::XMFLOAT2 bounds{ numFont->MeasureText(numText, textScale) };
        const float drawX{ ComputeAlignedX(m_config.numberPos.x * scaleX, bounds.x, m_config.numberAlign) };
        const float drawY{ m_config.numberPos.y * scaleY };

        numFont->Draw(numText, drawX, drawY, textScale, m_config.numberColor);
    }

    // Loading Text
    if (!m_config.loadingText.empty())
    {
        FontTTF* const lblFont{ ResolveFont(m_config.labelFontPath) };
        const float basePx{ (std::max)(1.0f, lblFont->GetBaseFontSize()) };
        const float targetPx{ (std::max)(8.0f, m_config.labelFontSize) };
        const float textScale{ (targetPx / basePx) * uniformScale };

        const DirectX::XMFLOAT2 bounds{ lblFont->MeasureText(m_config.loadingText, textScale) };
        const float drawX{ ComputeAlignedX(m_config.labelPos.x * scaleX, bounds.x, m_config.labelAlign) };
        const float drawY{ m_config.labelPos.y * scaleY };

        lblFont->Draw(m_config.loadingText, drawX, drawY, textScale, m_config.labelColor);
    }
}

void LoadingScreenComponent::DrawInspector()
{
    static constexpr const char* kAlignNames[]{ "Left", "Center", "Right" };

    ImGui::TextDisabled("EDITOR PREVIEW");
    ImGui::SliderFloat("Preview Fill", &m_config.editorPreviewProgress, 0.0f, 1.0f, "%.2f");
    ImGui::DragInt("Sort Order (Z-Layer)", &m_config.sortOrder, 1.0f, -1000, 1000);

    ImGui::Separator();
    ImGui::TextDisabled("3D MODEL TURNTABLE");
    InputStdString("Target Object Name (Empty = Auto)", m_config.targetModelName);
    ImGui::DragFloat("Spin Speed (deg/s)", &m_config.spinSpeedDegPerSec, 1.0f, -720.0f, 720.0f, "%.1f deg/s");

    ImGui::Separator();
    ImGui::TextDisabled("MINIMUM TRANSITION TIMING");
    ImGui::DragFloat("Min Display Duration (s)", &m_config.minDisplayDuration, 0.05f, 0.2f, 15.0f);
    ImGui::DragFloat("Fade Out Duration (s)", &m_config.fadeOutDuration, 0.05f, 0.0f, 5.0f);
    ImGui::DragFloat("Fade In Duration (s)", &m_config.fadeInDuration, 0.05f, 0.0f, 5.0f);
    ImGui::ColorEdit4("Fade Color", &m_config.fadeColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("FONTS (EDITABLE SDF .TTF)");
    bool anyFontChanged{ InputStdString("Default Font (.ttf)", m_config.defaultFontPath) };
    anyFontChanged |= InputStdString("Number Font (.ttf)", m_config.numberFontPath);
    anyFontChanged |= InputStdString("Loading Text Font (.ttf)", m_config.labelFontPath);
    if (anyFontChanged || ImGui::Button("Reload Fonts"))
    {
        ReloadFonts();
    }

    ImGui::Separator();
    ImGui::TextDisabled("PROGRESS NUMBER (NO '%' SIGN)");
    ImGui::DragFloat2("Number Pos (1920x1080)", &m_config.numberPos.x, 1.0f);
    ImGui::DragFloat("Number Size (px)", &m_config.numberFontSize, 0.5f, 8.0f, 256.0f, "%.1f px");
    {
        int alignIdx{ static_cast<int>(m_config.numberAlign) };
        if (ImGui::Combo("Number Align", &alignIdx, kAlignNames, IM_ARRAYSIZE(kAlignNames)))
        {
            m_config.numberAlign = static_cast<TextAlign>(alignIdx);
        }
    }
    ImGui::ColorEdit4("Number Color", &m_config.numberColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("LOADING LABEL");
    InputStdString("Loading Text", m_config.loadingText);
    ImGui::DragFloat2("Label Pos (1920x1080)", &m_config.labelPos.x, 1.0f);
    ImGui::DragFloat("Label Size (px)", &m_config.labelFontSize, 0.5f, 8.0f, 256.0f, "%.1f px");
    {
        int alignIdx{ static_cast<int>(m_config.labelAlign) };
        if (ImGui::Combo("Label Align", &alignIdx, kAlignNames, IM_ARRAYSIZE(kAlignNames)))
        {
            m_config.labelAlign = static_cast<TextAlign>(alignIdx);
        }
    }
    ImGui::ColorEdit4("Label Color", &m_config.labelColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("PROGRESS BAR (EDITABLE IN GUI)");
    bool spriteChanged{ false };
    spriteChanged |= InputStdString("Bar Track Sprite (Optional)", m_config.barTrackSpritePath);
    spriteChanged |= InputStdString("Bar Fill Sprite (Optional)", m_config.barFillSpritePath);
    if (spriteChanged || ImGui::Button("Reload Bar Sprites"))
    {
        ReloadBarSprites();
    }
    ImGui::DragFloat2("Bar Center Pos (1920x1080)", &m_config.barCenterPos.x, 1.0f);
    ImGui::DragFloat2("Bar Size (W, H)", &m_config.barSize.x, 1.0f, 4.0f, 1920.0f);
    ImGui::DragFloat2("Bar Fill Padding (X, Y)", &m_config.barFillPadding.x, 0.5f, 0.0f, 100.0f);
    ImGui::ColorEdit4("Bar Track Color", &m_config.barTrackColor.x);
    ImGui::ColorEdit4("Bar Fill Color", &m_config.barFillColor.x);
}

void LoadingScreenComponent::Serialize(nlohmann::json& outJson) const
{
    outJson["SortOrder"] = m_config.sortOrder;
    outJson["TargetModelName"] = m_config.targetModelName;
    outJson["SpinSpeedDegPerSec"] = m_config.spinSpeedDegPerSec;
    outJson["MinDisplayDuration"] = m_config.minDisplayDuration;
    outJson["FadeOutDuration"] = m_config.fadeOutDuration;
    outJson["FadeInDuration"] = m_config.fadeInDuration;
    outJson["FadeColor"] = { m_config.fadeColor.x, m_config.fadeColor.y, m_config.fadeColor.z, m_config.fadeColor.w };

    outJson["DefaultFontPath"] = m_config.defaultFontPath;
    outJson["NumberFontPath"] = m_config.numberFontPath;
    outJson["NumberPos"] = { m_config.numberPos.x, m_config.numberPos.y };
    outJson["NumberFontSize"] = m_config.numberFontSize;
    outJson["NumberAlign"] = static_cast<int>(m_config.numberAlign);
    outJson["NumberColor"] = { m_config.numberColor.x, m_config.numberColor.y, m_config.numberColor.z, m_config.numberColor.w };

    outJson["LoadingText"] = m_config.loadingText;
    outJson["LabelFontPath"] = m_config.labelFontPath;
    outJson["LabelPos"] = { m_config.labelPos.x, m_config.labelPos.y };
    outJson["LabelFontSize"] = m_config.labelFontSize;
    outJson["LabelAlign"] = static_cast<int>(m_config.labelAlign);
    outJson["LabelColor"] = { m_config.labelColor.x, m_config.labelColor.y, m_config.labelColor.z, m_config.labelColor.w };

    outJson["BarTrackSpritePath"] = m_config.barTrackSpritePath;
    outJson["BarFillSpritePath"] = m_config.barFillSpritePath;
    outJson["BarCenterPos"] = { m_config.barCenterPos.x, m_config.barCenterPos.y };
    outJson["BarSize"] = { m_config.barSize.x, m_config.barSize.y };
    outJson["BarFillPadding"] = { m_config.barFillPadding.x, m_config.barFillPadding.y };
    outJson["BarTrackColor"] = { m_config.barTrackColor.x, m_config.barTrackColor.y, m_config.barTrackColor.z, m_config.barTrackColor.w };
    outJson["BarFillColor"] = { m_config.barFillColor.x, m_config.barFillColor.y, m_config.barFillColor.z, m_config.barFillColor.w };
    outJson["EditorPreviewProgress"] = m_config.editorPreviewProgress;
}

void LoadingScreenComponent::Deserialize(const nlohmann::json& inJson)
{
    auto readFloat2 = [&](const char* key, DirectX::XMFLOAT2& out)
        {
            if (inJson.contains(key) && inJson[key].is_array() && inJson[key].size() == 2)
            {
                out.x = inJson[key][0];
                out.y = inJson[key][1];
            }
        };

    auto readFloat4 = [&](const char* key, DirectX::XMFLOAT4& out)
        {
            if (inJson.contains(key) && inJson[key].is_array() && inJson[key].size() == 4)
            {
                out.x = inJson[key][0];
                out.y = inJson[key][1];
                out.z = inJson[key][2];
                out.w = inJson[key][3];
            }
        };

    auto readAlign = [&](const char* key, TextAlign fallback) -> TextAlign
        {
            const int raw{ std::clamp(inJson.value(key, static_cast<int>(fallback)), 0, 2) };
            return static_cast<TextAlign>(raw);
        };

    m_config.sortOrder = inJson.value("SortOrder", m_config.sortOrder);
    m_config.targetModelName = inJson.value("TargetModelName", m_config.targetModelName);
    m_config.spinSpeedDegPerSec = inJson.value("SpinSpeedDegPerSec", m_config.spinSpeedDegPerSec);
    m_config.minDisplayDuration = inJson.value("MinDisplayDuration", m_config.minDisplayDuration);
    m_config.fadeOutDuration = inJson.value("FadeOutDuration", m_config.fadeOutDuration);
    m_config.fadeInDuration = inJson.value("FadeInDuration", m_config.fadeInDuration);
    readFloat4("FadeColor", m_config.fadeColor);

    m_config.defaultFontPath = inJson.value("DefaultFontPath", m_config.defaultFontPath);
    m_config.numberFontPath = inJson.value("NumberFontPath", m_config.numberFontPath);
    readFloat2("NumberPos", m_config.numberPos);
    m_config.numberFontSize = inJson.value("NumberFontSize", m_config.numberFontSize);
    m_config.numberAlign = readAlign("NumberAlign", m_config.numberAlign);
    readFloat4("NumberColor", m_config.numberColor);

    m_config.loadingText = inJson.value("LoadingText", m_config.loadingText);
    m_config.labelFontPath = inJson.value("LabelFontPath", m_config.labelFontPath);
    readFloat2("LabelPos", m_config.labelPos);
    m_config.labelFontSize = inJson.value("LabelFontSize", m_config.labelFontSize);
    m_config.labelAlign = readAlign("LabelAlign", m_config.labelAlign);
    readFloat4("LabelColor", m_config.labelColor);

    m_config.barTrackSpritePath = inJson.value("BarTrackSpritePath", m_config.barTrackSpritePath);
    m_config.barFillSpritePath = inJson.value("BarFillSpritePath", m_config.barFillSpritePath);
    readFloat2("BarCenterPos", m_config.barCenterPos);
    readFloat2("BarSize", m_config.barSize);
    readFloat2("BarFillPadding", m_config.barFillPadding);
    readFloat4("BarTrackColor", m_config.barTrackColor);
    readFloat4("BarFillColor", m_config.barFillColor);
    m_config.editorPreviewProgress = inJson.value("EditorPreviewProgress", m_config.editorPreviewProgress);

    m_elapsedTimer = 0.0f;
    m_displayedProgress = 0.0f;
    m_hasTriggeredTransition = false;

    if (m_isInitialized)
    {
        ReloadFonts();
        ReloadBarSprites();
    }
}