#include <algorithm>
#include <cmath>
#include <filesystem>
#include "EditorManager.h"
#include "FontTTF.h"
#include "GameObject.h"
#include "Graphics.h"
#include "Primitive.h"
#include "TutorialPromptComponent.h"
#include "TutorialPromptManager.h"
#include "UI2DBatcher.h"
#include "UIResizedWindow.h"

namespace
{
    inline constexpr float kSdfBaseFontSize{ 48.0f };

    [[nodiscard]] constexpr float Lerp(float a, float b, float t) noexcept
    {
        return a + (b - a) * t;
    }
}

TutorialPromptManager::TutorialPromptManager() noexcept = default;
TutorialPromptManager::~TutorialPromptManager() = default;

void TutorialPromptManager::ResetRuntimeState() noexcept
{
    for (auto& entry : m_entries)
    {
        entry.isInsideZone = false;
        entry.hasTriggeredOnce = false;
        entry.activeTimer = 0.0f;
        entry.currentAlpha = 0.0f;
    }
}

void TutorialPromptManager::ClearAll() noexcept
{
    m_entries.clear();
}

void TutorialPromptManager::RegisterPrompt(const TutorialPromptEntry& entry) noexcept
{
    if (!entry.component || !entry.owner) return;

    for (auto& existing : m_entries)
    {
        if (existing.component == entry.component)
        {
            existing.owner = entry.owner;
            existing.promptHash = entry.promptHash;
            existing.worldPosition = entry.worldPosition;
            existing.proximityRadius = entry.proximityRadius;
            existing.useProximitySphere = entry.useProximitySphere;
            existing.oneShot = entry.oneShot;
            return;
        }
    }

    m_entries.push_back(entry);
}

void TutorialPromptManager::UnregisterPrompt(const TutorialPromptComponent* component) noexcept
{
    if (!component) return;

    const auto eraseIt{ std::remove_if(
        m_entries.begin(),
        m_entries.end(),
        [component](const TutorialPromptEntry& item) noexcept
        {
            return item.component == component;
        }) };

    if (eraseIt != m_entries.end())
    {
        m_entries.erase(eraseIt, m_entries.end());
    }
}

void TutorialPromptManager::NotifyPlayerEntered(const GameObject* triggerOwner) noexcept
{
    if (!triggerOwner) return;

    for (auto& entry : m_entries)
    {
        if (entry.owner != triggerOwner || !entry.component) continue;
        if (entry.oneShot && entry.hasTriggeredOnce) continue;

        entry.isInsideZone = true;
        entry.hasTriggeredOnce = true;
        entry.activeTimer = entry.component->GetDisplayDuration();
    }
}

void TutorialPromptManager::NotifyPlayerExited(const GameObject* triggerOwner) noexcept
{
    if (!triggerOwner) return;

    for (auto& entry : m_entries)
    {
        if (entry.owner == triggerOwner)
        {
            entry.isInsideZone = false;
        }
    }
}

void TutorialPromptManager::EnsurePrimitiveInitialized() noexcept
{
    if (m_primitive) return;

    if (auto* const device{ Graphics::Instance().GetDevice() })
    {
        m_primitive = std::make_unique<Primitive>(device);
    }
}

FontTTF* TutorialPromptManager::GetOrLoadFont(std::string_view ttfPath) noexcept
{
    if (ttfPath.empty()) return nullptr;

    for (const auto& cached : m_fontCache)
    {
        if (cached.path == ttfPath)
        {
            return cached.font.get();
        }
    }

    std::error_code ec{};
    if (!std::filesystem::is_regular_file(ttfPath, ec))
    {
        return nullptr;
    }

    auto font{ std::make_unique<FontTTF>() };
    if (!font->Initialize(std::string{ ttfPath }, kSdfBaseFontSize))
    {
        return nullptr;
    }

    FontTTF* const rawPtr{ font.get() };
    m_fontCache.push_back(CachedFont{ std::string{ ttfPath }, std::move(font) });
    return rawPtr;
}

void TutorialPromptManager::Update(float dt, const DirectX::XMFLOAT3& playerPos, bool hasPlayer) noexcept
{
    for (auto& entry : m_entries)
    {
        if (!entry.component || !entry.owner || !entry.owner->IsActive())
        {
            entry.currentAlpha = 0.0f;
            continue;
        }

        const auto triggerMode{ entry.component->GetTriggerMode() };

        if (triggerMode == TutorialPromptComponent::TriggerMode::always_active)
        {
            entry.isInsideZone = true;
        }
        else if (triggerMode == TutorialPromptComponent::TriggerMode::proximity_sphere && hasPlayer)
        {
            const DirectX::XMFLOAT4X4 worldMat{ entry.owner->transform.GetWorldMatrix() };
            const float dx{ playerPos.x - worldMat._41 };
            const float dy{ playerPos.y - worldMat._42 };
            const float dz{ playerPos.z - worldMat._43 };
            const float distSq{ (dx * dx) + (dy * dy) + (dz * dz) };
            const float radiusSq{ entry.proximityRadius * entry.proximityRadius };

            const bool nowInside{ distSq <= radiusSq };
            if (nowInside && !entry.isInsideZone)
            {
                if (!entry.oneShot || !entry.hasTriggeredOnce)
                {
                    entry.isInsideZone = true;
                    entry.hasTriggeredOnce = true;
                    entry.activeTimer = entry.component->GetDisplayDuration();
                }
            }
            else if (!nowInside && entry.isInsideZone)
            {
                entry.isInsideZone = false;
            }
        }

        // Determine target visibility alpha
        bool shouldShow{ false };
        if (entry.component->IsStayWhileInside())
        {
            shouldShow = entry.isInsideZone;
        }
        else
        {
            if (entry.activeTimer > 0.0f)
            {
                entry.activeTimer = (std::max)(0.0f, entry.activeTimer - dt);
                shouldShow = true;
            }
        }

        const float targetAlpha{ shouldShow ? 1.0f : 0.0f };
        const float fadeSpeed{ (std::max)(1.0f, entry.component->GetFadeSpeed()) };
        const float blend{ 1.0f - std::exp(-fadeSpeed * dt) };
        entry.currentAlpha = Lerp(entry.currentAlpha, targetAlpha, blend);

        if (std::abs(entry.currentAlpha - targetAlpha) < 0.005f)
        {
            entry.currentAlpha = targetAlpha;
        }
    }
}

void TutorialPromptManager::Render(ID3D11DeviceContext* dc, float screenW, float screenH)
{
    if (!dc || screenW <= 0.0f || screenH <= 0.0f || m_entries.empty())
    {
        return;
    }

    EnsurePrimitiveInitialized();

    const bool isEditMode{ EditorManager::Instance().GetEditorMode() != EditorMode::Play };
    const InputDevice liveDevice{ Input::Instance().GetLastUsedDevice() };
    const Language liveLanguage{ LocalizationManager::Instance().GetLanguage() };

    for (auto& entry : m_entries)
    {
        if (!entry.component || !entry.owner || !entry.owner->IsActive())
        {
            continue;
        }

        // In Edit Mode, allow previewing the currently selected prompt object directly in the Scene View
        const bool isEditPreview{ isEditMode && entry.component->IsEditorPreviewEnabled() && EditorManager::Instance().IsObjectSelected(entry.owner) };
        const float alpha{ isEditPreview ? 1.0f : entry.currentAlpha };
        if (alpha <= 0.005f)
        {
            continue;
        }

        entry.component->RenderPrompt(dc, m_primitive.get(), screenW, screenH, alpha, liveDevice, liveLanguage, isEditPreview);
    }
}