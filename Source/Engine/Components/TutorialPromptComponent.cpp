#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <imgui.h>
#include "System/AssetManager.h"
#include "System/CollisionLayer.h"
#include "System/Graphics.h"
#include "System/ShapeRenderer.h"
#include "System/TutorialPromptManager.h"
#include "ComponentRegistry.h"
#include "EditorManager.h"
#include "FontTTF.h"
#include "GameObject.h"
#include "Primitive.h"
#include "StaticMeshColliderComponent.h"
#include "StringHash.h"
#include "TutorialPromptComponent.h"
#include "UI2DBatcher.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

namespace
{
    [[nodiscard]] std::string OpenAssetFileDialog(const char* filter) noexcept
    {
        char filename[MAX_PATH]{ "" };
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = filter;
        ofn.lpstrFile = filename;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

        if (!GetOpenFileNameA(&ofn))
        {
            return {};
        }

        std::error_code ec{};
        const std::filesystem::path absPath{ filename };
        const std::filesystem::path relPath{ std::filesystem::relative(absPath, std::filesystem::current_path(ec), ec) };
        if (!ec && !relPath.empty() && relPath.native().find(L"..") != 0)
        {
            return relPath.generic_string();
        }
        return absPath.generic_string();
    }

    [[nodiscard]] DirectX::XMFLOAT2 GetAnchorNormalized(TutorialPromptComponent::AnchorPreset preset) noexcept
    {
        switch (preset)
        {
        case TutorialPromptComponent::AnchorPreset::top_left:      return { 0.0f, 0.0f };
        case TutorialPromptComponent::AnchorPreset::top_center:    return { 0.5f, 0.0f };
        case TutorialPromptComponent::AnchorPreset::top_right:     return { 1.0f, 0.0f };
        case TutorialPromptComponent::AnchorPreset::center_left:   return { 0.0f, 0.5f };
        case TutorialPromptComponent::AnchorPreset::center:        return { 0.5f, 0.5f };
        case TutorialPromptComponent::AnchorPreset::center_right:  return { 1.0f, 0.5f };
        case TutorialPromptComponent::AnchorPreset::bottom_left:   return { 0.0f, 1.0f };
        case TutorialPromptComponent::AnchorPreset::bottom_center: return { 0.5f, 1.0f };
        case TutorialPromptComponent::AnchorPreset::bottom_right:  return { 1.0f, 1.0f };
        }
        return { 0.5f, 0.5f };
    }

    bool InputUtf8String(const char* label, std::string& value)
    {
        char buffer[512]{};
        strncpy_s(buffer, sizeof(buffer), value.c_str(), _TRUNCATE);
        if (ImGui::InputText(label, buffer, sizeof(buffer)))
        {
            value = buffer;
            return true;
        }
        return false;
    }

    // Draws backdrop 
    void DrawRebelAerosolBackdrop(
        Primitive* primitive,
        float boxX,
        float boxY,
        float boxW,
        float boxH,
        float skewDeg,
        float jaggedPx,
        float accentThicknessPx,
        const DirectX::XMFLOAT4& baseColor,
        const DirectX::XMFLOAT4& shadowColor,
        const DirectX::XMFLOAT4& accentColor,
        float fadeAlpha) noexcept
    {
        if (!primitive || boxW <= 1.0f || boxH <= 1.0f) return;

        const float skewRad{ DirectX::XMConvertToRadians(skewDeg) };
        const float skewShiftX{ std::tan(skewRad) * (boxH * 0.5f) };
        const float notchX{ jaggedPx };

        auto emitGraffitiBody = [&](float ox, float oy, float expandX, float expandY, const DirectX::XMFLOAT4& col) noexcept
            {
                const float a{ col.w * fadeAlpha };
                if (a <= 0.001f) return;

                const float l{ boxX + ox - expandX };
                const float r{ boxX + boxW + ox + expandX };
                const float t{ boxY + oy - expandY };
                const float b{ boxY + boxH + oy + expandY };
                const float midY{ (t + b) * 0.5f };

                // 6-vertex polygon (slanted top/bottom + razor-notched left/right ends)
                const DirectX::XMFLOAT2 pTL{ l + skewShiftX, t };
                const DirectX::XMFLOAT2 pTR{ r + skewShiftX + (notchX * 0.45f), t };
                const DirectX::XMFLOAT2 pMidR{ r + notchX, midY };
                const DirectX::XMFLOAT2 pBR{ r - skewShiftX, b };
                const DirectX::XMFLOAT2 pBL{ l - skewShiftX - (notchX * 0.45f), b };
                const DirectX::XMFLOAT2 pMidL{ l - notchX, midY };

                primitive->Triangle(pTL.x, pTL.y, pTR.x, pTR.y, pMidR.x, pMidR.y, col.x, col.y, col.z, a);
                primitive->Triangle(pTL.x, pTL.y, pMidR.x, pMidR.y, pBR.x, pBR.y, col.x, col.y, col.z, a);
                primitive->Triangle(pTL.x, pTL.y, pBR.x, pBR.y, pBL.x, pBL.y, col.x, col.y, col.z, a);
                primitive->Triangle(pTL.x, pTL.y, pBL.x, pBL.y, pMidL.x, pMidL.y, col.x, col.y, col.z, a);
            };

        // Offset Shadow Layer
        emitGraffitiBody(6.0f, 6.0f, 3.0f, 2.0f, shadowColor);

        // Main Custom-Colored Body Layer
        emitGraffitiBody(0.0f, 0.0f, 0.0f, 0.0f, baseColor);

        // Under-Slash 
        const float accentAlpha{ accentColor.w * fadeAlpha };
        if (accentThicknessPx > 0.1f && accentAlpha > 0.001f)
        {
            const float slashTop{ boxY + boxH - (accentThicknessPx * 0.5f) };
            const float slashBot{ slashTop + accentThicknessPx };
            const float slashLeft{ boxX - skewShiftX - (notchX * 0.55f) };
            const float slashRight{ boxX + boxW - skewShiftX + (notchX * 0.75f) };
            const float slashSkew{ std::tan(skewRad) * accentThicknessPx };

            const DirectX::XMFLOAT2 sTL{ slashLeft + slashSkew, slashTop };
            const DirectX::XMFLOAT2 sTR{ slashRight + slashSkew, slashTop };
            const DirectX::XMFLOAT2 sBL{ slashLeft - slashSkew, slashBot };
            const DirectX::XMFLOAT2 sBR{ slashRight - slashSkew, slashBot };

            primitive->Triangle(sTL.x, sTL.y, sTR.x, sTR.y, sBR.x, sBR.y, accentColor.x, accentColor.y, accentColor.z, accentAlpha);
            primitive->Triangle(sTL.x, sTL.y, sBR.x, sBR.y, sBL.x, sBL.y, accentColor.x, accentColor.y, accentColor.z, accentAlpha);
        }
    }
}

TutorialPromptComponent::~TutorialPromptComponent()
{
    TutorialPromptManager::Instance().UnregisterPrompt(this);
}

void TutorialPromptComponent::OnAttach(GameObject* owner) noexcept
{
    IComponent::OnAttach(owner);
    if (m_triggerMode == TriggerMode::physics_volume)
    {
        ConfigureTriggerCollider();
    }
    SyncWithManager();
}

void TutorialPromptComponent::OnEnable() noexcept
{
    SyncWithManager();
}

void TutorialPromptComponent::OnDisable() noexcept
{
    TutorialPromptManager::Instance().UnregisterPrompt(this);
}

void TutorialPromptComponent::Update(float /*dt*/)
{
    // Keep world coordinates synchronized while moves the trigger in Edit Mode
    if (EditorManager::Instance().GetEditorMode() != EditorMode::Play)
    {
        SyncWithManager();
    }
}

void TutorialPromptComponent::ConfigureTriggerCollider() noexcept
{
    if (!m_owner) return;

    auto* collider{ m_owner->GetComponent<StaticMeshColliderComponent>() };
    if (!collider)
    {
        StaticColliderConfig cfg{};
        cfg.shapeType = ColliderShapeType::Box;
        cfg.layer = CollisionLayer::TriggerVolume;
        cfg.collidesWith = CollisionLayer::Player;
        cfg.proxyExtents = { 6.0f, 3.0f, 6.0f };
        cfg.isTrigger = true;
        m_owner->AddComponent<StaticMeshColliderComponent>(cfg);
        return;
    }

    auto& cfg{ collider->GetConfig() };
    cfg.layer = CollisionLayer::TriggerVolume;
    cfg.collidesWith = CollisionLayer::Player;
    cfg.isTrigger = true;
    collider->MarkDirty();
}

void TutorialPromptComponent::SyncWithManager() noexcept
{
    if (!m_owner) return;

    if (!m_owner->IsActive())
    {
        TutorialPromptManager::Instance().UnregisterPrompt(this);
        return;
    }

    const DirectX::XMFLOAT4X4 worldMat{ m_owner->transform.GetWorldMatrix() };
    TutorialPromptEntry entry{};
    entry.component = this;
    entry.owner = m_owner;
    entry.promptHash = Core::RuntimeHash(m_owner->GetName());
    entry.worldPosition = { worldMat._41, worldMat._42, worldMat._43 };
    entry.proximityRadius = m_proximityRadius;
    entry.useProximitySphere = (m_triggerMode == TriggerMode::proximity_sphere);
    entry.oneShot = m_oneShot;

    TutorialPromptManager::Instance().RegisterPrompt(entry);
}

bool TutorialPromptComponent::LoadSpriteAsset(
    std::string_view path,
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& outSrv,
    DirectX::XMFLOAT2& outSize) noexcept
{
    if (path.empty())
    {
        outSrv.Reset();
        return false;
    }

    auto* const device{ Graphics::Instance().GetDevice() };
    if (!device) return false;

    outSrv = Engine::System::AssetManager::Instance().GetOrLoadTexture(device, path);
    if (!outSrv)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D11Resource> resource{};
    outSrv->GetResource(resource.GetAddressOf());
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex2D{};
    if (resource && SUCCEEDED(resource.As(&tex2D)))
    {
        D3D11_TEXTURE2D_DESC desc{};
        tex2D->GetDesc(&desc);
        outSize = {
            static_cast<float>((std::max)(1u, desc.Width)),
            static_cast<float>((std::max)(1u, desc.Height))
        };
    }

    return true;
}

void TutorialPromptComponent::RebuildLayoutCache(FontTTF* activeFont, std::string_view activeText, float fontSizePx) noexcept
{
    m_segmentCount = 0;
    m_cachedContentWidthRefPx = 0.0f;

    const float fontBasePx{ activeFont ? (std::max)(1.0f, activeFont->GetBaseFontSize()) : 48.0f };
    const float refFontScale{ (std::max)(8.0f, fontSizePx) / fontBasePx };

    constexpr std::string_view kIconToken{ "{ICON}" };
    std::size_t cursor{ 0 };

    while (cursor < activeText.size() && m_segmentCount < kMaxSegments)
    {
        const std::size_t tokenPos{ activeText.find(kIconToken, cursor) };
        if (tokenPos == std::string_view::npos)
        {
            const std::string_view tail{ activeText.substr(cursor) };
            if (!tail.empty())
            {
                const float textW{ activeFont ? activeFont->MeasureText(tail, refFontScale).x : (static_cast<float>(tail.size()) * fontSizePx * 0.5f) };
                m_segments[m_segmentCount++] = LayoutSegment{
                    SegmentKind::text,
                    cursor,
                    tail.size(),
                    textW
                };
                m_cachedContentWidthRefPx += textW;
            }
            break;
        }

        if (tokenPos > cursor)
        {
            const std::string_view prefix{ activeText.substr(cursor, tokenPos - cursor) };
            const float textW{ activeFont ? activeFont->MeasureText(prefix, refFontScale).x : (static_cast<float>(prefix.size()) * fontSizePx * 0.5f) };
            m_segments[m_segmentCount++] = LayoutSegment{
                SegmentKind::text,
                cursor,
                prefix.size(),
                textW
            };
            m_cachedContentWidthRefPx += textW;
        }

        if (m_segmentCount < kMaxSegments)
        {
            m_segments[m_segmentCount++] = LayoutSegment{
                SegmentKind::icon,
                tokenPos,
                kIconToken.size(),
                m_iconSizePx.x
            };
            m_cachedContentWidthRefPx += m_iconSizePx.x;

            // Add spacing gap if another segment follows the icon
            if (tokenPos + kIconToken.size() < activeText.size())
            {
                m_cachedContentWidthRefPx += m_iconTextGapPx;
            }
        }

        cursor = tokenPos + kIconToken.size();
    }

    m_cachedContentHeightRefPx = (std::max)(fontSizePx, m_iconSizePx.y);
    m_layoutDirty = false;
}

void TutorialPromptComponent::RenderPrompt(
    ID3D11DeviceContext* dc,
    Primitive* primitive,
    float screenW,
    float screenH,
    float fadeAlpha,
    InputDevice liveDevice,
    Language liveLanguage,
    bool isEditPreview)
{
    if (!dc || fadeAlpha <= 0.005f) return;

    const Language activeLanguage{ isEditPreview ? m_previewLanguage : liveLanguage };
    const InputDevice activeDevice{ isEditPreview ? m_previewDevice : liveDevice };

    const bool isJapanese{ activeLanguage == Language::japanese };
    const std::string_view activeText{ isJapanese ? std::string_view{ m_japaneseText } : std::string_view{ m_englishText } };
    if (activeText.empty()) return;

    const std::string_view activeFontPath{ isJapanese ? std::string_view{ m_japaneseFontPath } : std::string_view{ m_englishFontPath } };
    const float activeFontSizePx{ isJapanese ? m_japaneseFontSizePx : m_englishFontSizePx };
    const float activeBaselineOffsetY{ isJapanese ? m_japaneseBaselineOffsetY : m_englishBaselineOffsetY };

    FontTTF* activeFont{ TutorialPromptManager::Instance().GetOrLoadFont(activeFontPath) };
    if (!activeFont)
    {
        // Fallback to the opposite font if one path is missing
        const std::string_view fallbackPath{ isJapanese ? std::string_view{ m_englishFontPath } : std::string_view{ m_japaneseFontPath } };
        activeFont = TutorialPromptManager::Instance().GetOrLoadFont(fallbackPath);
    }

    if (m_layoutDirty ||
        m_cachedLayoutLanguage != activeLanguage ||
        std::abs(m_cachedLayoutFontSize - activeFontSizePx) > 0.01f ||
        std::abs(m_cachedLayoutIconWidth - m_iconSizePx.x) > 0.01f ||
        std::abs(m_cachedLayoutIconGap - m_iconTextGapPx) > 0.01f)
    {
        RebuildLayoutCache(activeFont, activeText, activeFontSizePx);
        m_cachedLayoutLanguage = activeLanguage;
        m_cachedLayoutFontSize = activeFontSizePx;
        m_cachedLayoutIconWidth = m_iconSizePx.x;
        m_cachedLayoutIconGap = m_iconTextGapPx;
    }

    const float scaleX{ screenW / kReferenceWidth };
    const float scaleY{ screenH / kReferenceHeight };
    const float uniformScale{ (std::min)(scaleX, scaleY) };

    const float contentW{ m_cachedContentWidthRefPx * uniformScale };
    const float contentH{ m_cachedContentHeightRefPx * uniformScale };
    const float padX{ m_paddingPx.x * uniformScale };
    const float padY{ m_paddingPx.y * uniformScale };
    const float boxW{ contentW + (padX * 2.0f) };
    const float boxH{ contentH + (padY * 2.0f) };

    const DirectX::XMFLOAT2 anchorNorm{ GetAnchorNormalized(m_anchor) };
    const float centerX{ (anchorNorm.x * screenW) + (m_offsetPx.x * scaleX) };
    const float centerY{ (anchorNorm.y * screenH) + (m_offsetPx.y * scaleY) };
    const float boxX{ centerX - (boxW * 0.5f) };
    const float boxY{ centerY - (boxH * 0.5f) };

    // Flush any UIImageComponents below m_sortOrder -1 so backdrop layers properly
    Engine::Graphics::UI2DBatcher::Instance().FlushUpTo(dc, screenW, screenH, m_sortOrder - 1);

    auto* const rs{ Graphics::Instance().GetRenderState() };
    dc->OMSetBlendState(rs->GetBlendState(BlendState::Transparency), nullptr, 0xFFFFFFFF);
    dc->OMSetDepthStencilState(rs->GetDepthStencilState(DepthState::NoTestNoWrite), 0);

    // Render Backdrop (Custom Sprite if set, otherwise just a rectangle)
    if (m_showBackdrop)
    {
        if (m_customBackdropSrv)
        {
            Engine::Graphics::UIDrawCommand bgCmd{};
            bgCmd.srv = m_customBackdropSrv.Get();
            bgCmd.positionPx = { centerX, centerY };
            bgCmd.sizePx = { boxW, boxH };
            bgCmd.pivot = { 0.5f, 0.5f };
            bgCmd.color = { m_backdropColor.x, m_backdropColor.y, m_backdropColor.z, m_backdropColor.w * fadeAlpha };
            bgCmd.sortOrder = m_sortOrder;
            Engine::Graphics::UI2DBatcher::Instance().Submit(bgCmd);
        }
        else if (primitive)
        {
            DrawRebelAerosolBackdrop(
                primitive,
                boxX, boxY, boxW, boxH,
                m_skewAngleDeg,
                m_taperJaggednessPx * uniformScale,
                m_accentThicknessPx * uniformScale,
                m_backdropColor,
                m_shadowColor,
                m_accentSlashColor,
                fadeAlpha
            );
            primitive->Render(dc);
        }
    }

    // Submit Active Input Sprite (Gamepad Controller vs Keyboard) into UI2DBatcher
    ID3D11ShaderResourceView* const activeIconSrv{
        (activeDevice == InputDevice::Gamepad)
            ? (m_controllerSrv ? m_controllerSrv.Get() : m_keyboardSrv.Get())
            : (m_keyboardSrv ? m_keyboardSrv.Get() : m_controllerSrv.Get())
    };

    float penX{ boxX + padX };
    const float iconW{ m_iconSizePx.x * uniformScale };
    const float iconH{ m_iconSizePx.y * uniformScale };
    const float gapPx{ m_iconTextGapPx * uniformScale };

    for (std::size_t i{ 0 }; i < m_segmentCount; ++i)
    {
        const LayoutSegment& seg{ m_segments[i] };
        if (seg.kind == SegmentKind::icon)
        {
            if (activeIconSrv)
            {
                Engine::Graphics::UIDrawCommand iconCmd{};
                iconCmd.srv = activeIconSrv;
                iconCmd.positionPx = { penX + (iconW * 0.5f), centerY + (m_iconOffsetY * uniformScale) };
                iconCmd.sizePx = { iconW, iconH };
                iconCmd.pivot = { 0.5f, 0.5f };
                iconCmd.color = { 1.0f, 1.0f, 1.0f, fadeAlpha };
                iconCmd.sortOrder = m_sortOrder;
                Engine::Graphics::UI2DBatcher::Instance().Submit(iconCmd);
            }
            penX += iconW;
            if (i + 1 < m_segmentCount)
            {
                penX += gapPx;
            }
        }
        else
        {
            penX += seg.widthRefPx * uniformScale;
        }
    }

    // Flush icon quads at m_sortOrder before drawing crisp SDF text over top
    Engine::Graphics::UI2DBatcher::Instance().FlushUpTo(dc, screenW, screenH, m_sortOrder);

    // Draw Localized SDF Text
    if (activeFont)
    {
        const float fontBasePx{ (std::max)(1.0f, activeFont->GetBaseFontSize()) };
        const float drawScale{ ((std::max)(8.0f, activeFontSizePx) / fontBasePx) * uniformScale };
        const float textDrawY{ centerY + ((activeFontSizePx * 0.32f + activeBaselineOffsetY) * uniformScale) };

        float textPenX{ boxX + padX };
        for (std::size_t i{ 0 }; i < m_segmentCount; ++i)
        {
            const LayoutSegment& seg{ m_segments[i] };
            if (seg.kind == SegmentKind::text)
            {
                const std::string_view slice{ activeText.substr(seg.byteStart, seg.byteLength) };
                activeFont->Draw(slice, textPenX, textDrawY, drawScale, { 1.0f, 1.0f, 1.0f, fadeAlpha });
                textPenX += seg.widthRefPx * uniformScale;
            }
            else
            {
                textPenX += iconW;
                if (i + 1 < m_segmentCount)
                {
                    textPenX += gapPx;
                }
            }
        }
    }
}

void TutorialPromptComponent::DrawGizmo(const GizmoContext& ctx) noexcept
{
    if (!m_owner || !ctx.shapes) return;

    SyncWithManager();

    const bool isSelected{ EditorManager::Instance().IsObjectSelected(m_owner) };
    const bool categoryVisible{ (ctx.categoryMask & static_cast<std::uint32_t>(GizmoCategory::Triggers)) != 0 };
    if (!isSelected && (!m_showGizmo || !categoryVisible))
    {
        return;
    }

    const DirectX::XMFLOAT4 gizmoColor{ isSelected
        ? DirectX::XMFLOAT4{ 1.0f, 0.85f, 0.10f, 1.0f }   // Gold when selected
        : DirectX::XMFLOAT4{ 0.15f, 0.90f, 0.45f, 0.75f } // Emerald Green for Tutorial Trigger Zones
    };

    if (m_triggerMode == TriggerMode::proximity_sphere)
    {
        const DirectX::XMFLOAT4X4 worldMat{ m_owner->transform.GetWorldMatrix() };
        ctx.shapes->DrawSphere({ worldMat._41, worldMat._42, worldMat._43 }, m_proximityRadius, gizmoColor);
    }
    else if (m_triggerMode == TriggerMode::physics_volume)
    {
        DirectX::XMFLOAT3 boxCenter{ m_owner->GetPosition() };
        DirectX::XMFLOAT3 boxRotRad{
            DirectX::XMConvertToRadians(m_owner->GetRotation().x),
            DirectX::XMConvertToRadians(m_owner->GetRotation().y),
            DirectX::XMConvertToRadians(m_owner->GetRotation().z)
        };
        DirectX::XMFLOAT3 halfExtents{ 1.0f, 1.0f, 1.0f };

        if (auto* collider{ m_owner->GetComponent<StaticMeshColliderComponent>() })
        {
            const auto& cfg{ collider->GetConfig() };
            const DirectX::XMFLOAT4X4 worldMat{ m_owner->transform.GetWorldMatrix() };
            const DirectX::XMMATRIX objWorld{ DirectX::XMLoadFloat4x4(&worldMat) };

            DirectX::XMVECTOR vScale{}, vRotQuat{}, vTrans{};
            DirectX::XMMatrixDecompose(&vScale, &vRotQuat, &vTrans, objWorld);

            DirectX::XMFLOAT3 wScale{};
            DirectX::XMStoreFloat3(&wScale, vScale);
            halfExtents = {
                (std::max)(0.001f, cfg.proxyExtents.x * std::abs(wScale.x) * 0.5f),
                (std::max)(0.001f, cfg.proxyExtents.y * std::abs(wScale.y) * 0.5f),
                (std::max)(0.001f, cfg.proxyExtents.z * std::abs(wScale.z) * 0.5f)
            };

            const DirectX::XMVECTOR localOff{ DirectX::XMLoadFloat3(&cfg.localOffset) };
            DirectX::XMStoreFloat3(&boxCenter, DirectX::XMVector3TransformCoord(localOff, objWorld));
        }

        ctx.shapes->DrawBox(boxCenter, boxRotRad, halfExtents, gizmoColor);
    }
}

void TutorialPromptComponent::DrawInspector()
{
    ImGui::TextDisabled("EDITOR PREVIEW & TRIGGER ZONE");
    ImGui::Checkbox("Preview Prompt When Selected", &m_editorPreview);

    static constexpr const char* kPreviewLangNames[]{ "English", "Japanese (日本語)" };
    int prevLangIdx{ static_cast<int>(m_previewLanguage) };
    if (ImGui::Combo("Preview Language", &prevLangIdx, kPreviewLangNames, IM_ARRAYSIZE(kPreviewLangNames)))
    {
        m_previewLanguage = static_cast<Language>(prevLangIdx);
        m_layoutDirty = true;
    }

    static constexpr const char* kPreviewDevNames[]{ "Keyboard / Mouse", "Controller (Gamepad)" };
    int prevDevIdx{ static_cast<int>(m_previewDevice) };
    if (ImGui::Combo("Preview Input Device", &prevDevIdx, kPreviewDevNames, IM_ARRAYSIZE(kPreviewDevNames)))
    {
        m_previewDevice = static_cast<InputDevice>(prevDevIdx);
    }

    ImGui::Separator();

    static constexpr const char* kTriggerModeNames[]{ "Physics Trigger Volume (Box)", "Proximity Sphere", "Always Active (HUD)" };
    int modeIdx{ static_cast<int>(m_triggerMode) };
    if (ImGui::Combo("Trigger Mode", &modeIdx, kTriggerModeNames, IM_ARRAYSIZE(kTriggerModeNames)))
    {
        m_triggerMode = static_cast<TriggerMode>(modeIdx);
        if (m_triggerMode == TriggerMode::physics_volume)
        {
            ConfigureTriggerCollider();
        }
        SyncWithManager();
    }

    if (m_triggerMode == TriggerMode::proximity_sphere)
    {
        if (ImGui::DragFloat("Proximity Radius (m)", &m_proximityRadius, 0.1f, 0.5f, 50.0f, "%.1f m"))
        {
            SyncWithManager();
        }
    }
    else if (m_triggerMode == TriggerMode::physics_volume)
    {
        if (auto* collider{ m_owner ? m_owner->GetComponent<StaticMeshColliderComponent>() : nullptr })
        {
            IComponent* selectedComp{ EditorManager::Instance().GetSelectedComponent() };
            const bool isEditingBounds{ selectedComp == collider };
            if (ImGui::Button(isEditingBounds ? "Stop Editing Trigger Box" : "Edit Trigger Box Bounds", ImVec2{ -1.0f, 28.0f }))
            {
                EditorManager::Instance().SetSelectedComponent(isEditingBounds ? nullptr : collider);
            }
        }
    }

    ImGui::Checkbox("Stay Visible While Inside Zone", &m_stayWhileInside);
    if (!m_stayWhileInside)
    {
        ImGui::DragFloat("Display Duration (s)", &m_displayDuration, 0.1f, 0.2f, 30.0f, "%.1f s");
    }
    if (ImGui::Checkbox("One-Shot (Trigger Once)", &m_oneShot))
    {
        SyncWithManager();
    }
    ImGui::DragFloat("Fade Speed", &m_fadeSpeed, 0.5f, 1.0f, 30.0f);
    ImGui::Checkbox("Show Editor Gizmo", &m_showGizmo);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("INPUT PROMPT SPRITES (EXPLORER BROWSER)");

    // Controller Sprite Slot
    ImGui::Text("Controller Sprite:");
    ImGui::TextWrapped("%s", m_controllerSpritePath.empty() ? "<None>" : m_controllerSpritePath.c_str());
    if (ImGui::Button("Browse Controller Sprite..."))
    {
        const std::string chosen{ OpenAssetFileDialog("Image Files (*.png;*.dds;*.tga;*.jpg;*.jpeg)\0*.png;*.dds;*.tga;*.jpg;*.jpeg\0All Files (*.*)\0*.*\0") };
        if (!chosen.empty())
        {
            m_controllerSpritePath = chosen;
            LoadSpriteAsset(m_controllerSpritePath, m_controllerSrv, m_controllerNativeSize);
        }
    }
    if (m_controllerSrv)
    {
        ImGui::SameLine();
        ImGui::Image(reinterpret_cast<ImTextureID>(m_controllerSrv.Get()), ImVec2{ 32.0f, 32.0f });
    }

    ImGui::Spacing();

    // Keyboard Sprite Slot
    ImGui::Text("Keyboard Sprite:");
    ImGui::TextWrapped("%s", m_keyboardSpritePath.empty() ? "<None>" : m_keyboardSpritePath.c_str());
    if (ImGui::Button("Browse Keyboard Sprite..."))
    {
        const std::string chosen{ OpenAssetFileDialog("Image Files (*.png;*.dds;*.tga;*.jpg;*.jpeg)\0*.png;*.dds;*.tga;*.jpg;*.jpeg\0All Files (*.*)\0*.*\0") };
        if (!chosen.empty())
        {
            m_keyboardSpritePath = chosen;
            LoadSpriteAsset(m_keyboardSpritePath, m_keyboardSrv, m_keyboardNativeSize);
        }
    }
    if (m_keyboardSrv)
    {
        ImGui::SameLine();
        ImGui::Image(reinterpret_cast<ImTextureID>(m_keyboardSrv.Get()), ImVec2{ 32.0f, 32.0f });
    }

    m_layoutDirty |= ImGui::DragFloat2("Icon Size (px)", &m_iconSizePx.x, 0.5f, 8.0f, 256.0f);
    m_layoutDirty |= ImGui::DragFloat("Icon-Text Gap (px)", &m_iconTextGapPx, 0.5f, 0.0f, 100.0f);
    ImGui::DragFloat("Icon Vertical Offset", &m_iconOffsetY, 0.5f, -50.0f, 50.0f);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("LOCALIZED TEXT & DUAL FONTS (USE {ICON} TOKEN)");

    // English Block
    m_layoutDirty |= InputUtf8String("English Text", m_englishText);
    ImGui::TextDisabled("EN Font: %s", m_englishFontPath.c_str());
    if (ImGui::Button("Browse English Font (.ttf)..."))
    {
        const std::string chosen{ OpenAssetFileDialog("TrueType Font (*.ttf;*.otf)\0*.ttf;*.otf\0All Files (*.*)\0*.*\0") };
        if (!chosen.empty())
        {
            m_englishFontPath = chosen;
            m_layoutDirty = true;
        }
    }
    m_layoutDirty |= ImGui::DragFloat("English Font Size (px)", &m_englishFontSizePx, 0.5f, 10.0f, 128.0f);
    ImGui::DragFloat("English Baseline Offset Y", &m_englishBaselineOffsetY, 0.5f, -50.0f, 50.0f);

    ImGui::Spacing();

    // Japanese Block (CapsLock / IME enabled)
    m_layoutDirty |= InputUtf8String("Japanese Text (日本語)", m_japaneseText);
    ImGui::TextDisabled("JP Font: %s", m_japaneseFontPath.c_str());
    if (ImGui::Button("Browse Japanese Font (.ttf)..."))
    {
        const std::string chosen{ OpenAssetFileDialog("TrueType Font (*.ttf;*.otf)\0*.ttf;*.otf\0All Files (*.*)\0*.*\0") };
        if (!chosen.empty())
        {
            m_japaneseFontPath = chosen;
            m_layoutDirty = true;
        }
    }
    m_layoutDirty |= ImGui::DragFloat("Japanese Font Size (px)", &m_japaneseFontSizePx, 0.5f, 10.0f, 128.0f);
    ImGui::DragFloat("Japanese Baseline Offset Y", &m_japaneseBaselineOffsetY, 0.5f, -50.0f, 50.0f);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("REBEL AEROSOL OVERLAY & POSITION");

    static constexpr const char* kAnchorNames[]{
        "Top Left", "Top Center", "Top Right",
        "Center Left", "Center", "Center Right",
        "Bottom Left", "Bottom Center", "Bottom Right"
    };
    int anchorIdx{ static_cast<int>(m_anchor) };
    if (ImGui::Combo("Screen Anchor", &anchorIdx, kAnchorNames, IM_ARRAYSIZE(kAnchorNames)))
    {
        m_anchor = static_cast<AnchorPreset>(anchorIdx);
    }
    ImGui::DragFloat2("Screen Offset (1920x1080)", &m_offsetPx.x, 1.0f);
    ImGui::DragInt("Sort Order", &m_sortOrder, 1, -1000, 1000);

    ImGui::Checkbox("Show Backdrop Overlay", &m_showBackdrop);
    if (m_showBackdrop)
    {
        ImGui::ColorEdit4("Backdrop Color & Alpha", &m_backdropColor.x);
        ImGui::ColorEdit4("Shadow Color & Alpha", &m_shadowColor.x);
        ImGui::ColorEdit4("Accent Slash Color", &m_accentSlashColor.x);
        ImGui::DragFloat2("Padding (X, Y)", &m_paddingPx.x, 0.5f, 0.0f, 100.0f);
        ImGui::DragFloat("Graffiti Skew Angle (deg)", &m_skewAngleDeg, 0.5f, -45.0f, 45.0f);
        ImGui::DragFloat("Razor Taper Jaggedness", &m_taperJaggednessPx, 0.5f, 0.0f, 48.0f);
        ImGui::DragFloat("Accent Slash Thickness", &m_accentThicknessPx, 0.25f, 0.0f, 16.0f);

        if (ImGui::Button("Browse Custom Backdrop Sprite (Optional)..."))
        {
            const std::string chosen{ OpenAssetFileDialog("Image Files (*.png;*.dds;*.tga;*.jpg;*.jpeg)\0*.png;*.dds;*.tga;*.jpg;*.jpeg\0All Files (*.*)\0*.*\0") };
            if (!chosen.empty())
            {
                m_customBackdropSpritePath = chosen;
                LoadSpriteAsset(m_customBackdropSpritePath, m_customBackdropSrv, m_customBackdropNativeSize);
            }
        }
        if (m_customBackdropSrv)
        {
            ImGui::SameLine();
            if (ImGui::Button("Clear Sprite"))
            {
                m_customBackdropSpritePath.clear();
                m_customBackdropSrv.Reset();
            }
        }
    }
}

void TutorialPromptComponent::Serialize(nlohmann::json& outJson) const
{
    outJson["TriggerMode"] = static_cast<int>(m_triggerMode);
    outJson["ProximityRadius"] = m_proximityRadius;
    outJson["StayWhileInside"] = m_stayWhileInside;
    outJson["DisplayDuration"] = m_displayDuration;
    outJson["FadeSpeed"] = m_fadeSpeed;
    outJson["OneShot"] = m_oneShot;
    outJson["ShowGizmo"] = m_showGizmo;

    outJson["EnglishText"] = m_englishText;
    outJson["JapaneseText"] = m_japaneseText;

    outJson["EnglishFontPath"] = m_englishFontPath;
    outJson["EnglishFontSizePx"] = m_englishFontSizePx;
    outJson["EnglishBaselineOffsetY"] = m_englishBaselineOffsetY;

    outJson["JapaneseFontPath"] = m_japaneseFontPath;
    outJson["JapaneseFontSizePx"] = m_japaneseFontSizePx;
    outJson["JapaneseBaselineOffsetY"] = m_japaneseBaselineOffsetY;

    outJson["KeyboardSpritePath"] = m_keyboardSpritePath;
    outJson["ControllerSpritePath"] = m_controllerSpritePath;
    outJson["IconSizePx"] = { m_iconSizePx.x, m_iconSizePx.y };
    outJson["IconTextGapPx"] = m_iconTextGapPx;
    outJson["IconOffsetY"] = m_iconOffsetY;

    outJson["Anchor"] = static_cast<int>(m_anchor);
    outJson["OffsetPx"] = { m_offsetPx.x, m_offsetPx.y };
    outJson["SortOrder"] = m_sortOrder;

    outJson["ShowBackdrop"] = m_showBackdrop;
    outJson["BackdropColor"] = { m_backdropColor.x, m_backdropColor.y, m_backdropColor.z, m_backdropColor.w };
    outJson["ShadowColor"] = { m_shadowColor.x, m_shadowColor.y, m_shadowColor.z, m_shadowColor.w };
    outJson["AccentSlashColor"] = { m_accentSlashColor.x, m_accentSlashColor.y, m_accentSlashColor.z, m_accentSlashColor.w };
    outJson["PaddingPx"] = { m_paddingPx.x, m_paddingPx.y };
    outJson["SkewAngleDeg"] = m_skewAngleDeg;
    outJson["TaperJaggednessPx"] = m_taperJaggednessPx;
    outJson["AccentThicknessPx"] = m_accentThicknessPx;
    outJson["CustomBackdropSpritePath"] = m_customBackdropSpritePath;
}

void TutorialPromptComponent::Deserialize(const nlohmann::json& inJson)
{
    auto readFloat2 = [&](const char* key, DirectX::XMFLOAT2& out)
        {
            if (inJson.contains(key) && inJson[key].is_array() && inJson[key].size() == 2)
            {
                out = { inJson[key][0].get<float>(), inJson[key][1].get<float>() };
            }
        };

    auto readFloat4 = [&](const char* key, DirectX::XMFLOAT4& out)
        {
            if (inJson.contains(key) && inJson[key].is_array() && inJson[key].size() == 4)
            {
                out = {
                    inJson[key][0].get<float>(),
                    inJson[key][1].get<float>(),
                    inJson[key][2].get<float>(),
                    inJson[key][3].get<float>()
                };
            }
        };

    m_triggerMode = static_cast<TriggerMode>(inJson.value("TriggerMode", 0));
    m_proximityRadius = inJson.value("ProximityRadius", 4.0f);
    m_stayWhileInside = inJson.value("StayWhileInside", true);
    m_displayDuration = inJson.value("DisplayDuration", 3.5f);
    m_fadeSpeed = inJson.value("FadeSpeed", 10.0f);
    m_oneShot = inJson.value("OneShot", false);
    m_showGizmo = inJson.value("ShowGizmo", true);

    m_englishText = inJson.value("EnglishText", m_englishText);
    m_japaneseText = inJson.value("JapaneseText", m_japaneseText);

    m_englishFontPath = inJson.value("EnglishFontPath", m_englishFontPath);
    m_englishFontSizePx = inJson.value("EnglishFontSizePx", m_englishFontSizePx);
    m_englishBaselineOffsetY = inJson.value("EnglishBaselineOffsetY", m_englishBaselineOffsetY);

    m_japaneseFontPath = inJson.value("JapaneseFontPath", m_japaneseFontPath);
    m_japaneseFontSizePx = inJson.value("JapaneseFontSizePx", m_japaneseFontSizePx);
    m_japaneseBaselineOffsetY = inJson.value("JapaneseBaselineOffsetY", m_japaneseBaselineOffsetY);

    m_keyboardSpritePath = inJson.value("KeyboardSpritePath", "");
    m_controllerSpritePath = inJson.value("ControllerSpritePath", "");
    readFloat2("IconSizePx", m_iconSizePx);
    m_iconTextGapPx = inJson.value("IconTextGapPx", m_iconTextGapPx);
    m_iconOffsetY = inJson.value("IconOffsetY", m_iconOffsetY);

    m_anchor = static_cast<AnchorPreset>(inJson.value("Anchor", static_cast<int>(AnchorPreset::center_right)));
    readFloat2("OffsetPx", m_offsetPx);
    m_sortOrder = inJson.value("SortOrder", 50);

    m_showBackdrop = inJson.value("ShowBackdrop", true);
    readFloat4("BackdropColor", m_backdropColor);
    readFloat4("ShadowColor", m_shadowColor);
    readFloat4("AccentSlashColor", m_accentSlashColor);
    readFloat2("PaddingPx", m_paddingPx);
    m_skewAngleDeg = inJson.value("SkewAngleDeg", m_skewAngleDeg);
    m_taperJaggednessPx = inJson.value("TaperJaggednessPx", m_taperJaggednessPx);
    m_accentThicknessPx = inJson.value("AccentThicknessPx", m_accentThicknessPx);
    m_customBackdropSpritePath = inJson.value("CustomBackdropSpritePath", "");

    LoadSpriteAsset(m_keyboardSpritePath, m_keyboardSrv, m_keyboardNativeSize);
    LoadSpriteAsset(m_controllerSpritePath, m_controllerSrv, m_controllerNativeSize);
    LoadSpriteAsset(m_customBackdropSpritePath, m_customBackdropSrv, m_customBackdropNativeSize);

    m_layoutDirty = true;

    if (m_triggerMode == TriggerMode::physics_volume)
    {
        ConfigureTriggerCollider();
    }
    SyncWithManager();
}

REGISTER_COMPONENT(TutorialPromptComponent)