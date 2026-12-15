#pragma once

#include <cstdint>
#include <d3d11.h>
#include <DirectXMath.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "FontTTF.h"
#include "Input.h"
#include "LocalizationManager.h"
#include "Primitive.h"

class GameObject;
class TutorialPromptComponent;

// Contiguous POD descriptor registered by TutorialPromptComponent for zero-overhead spatial & render queries
struct TutorialPromptEntry
{
    TutorialPromptComponent* component{ nullptr };
    GameObject* owner{ nullptr };
    std::uint64_t            promptHash{ 0 };
    DirectX::XMFLOAT3        worldPosition{ 0.0f, 0.0f, 0.0f };
    float                    proximityRadius{ 4.0f };
    bool                     useProximitySphere{ false };
    bool                     isInsideZone{ false };
    bool                     hasTriggeredOnce{ false };
    bool                     oneShot{ false };
    float                    activeTimer{ 0.0f };
    float                    currentAlpha{ 0.0f };
};

class TutorialPromptManager final
{
public:
    [[nodiscard]] static TutorialPromptManager& Instance() noexcept
    {
        static TutorialPromptManager s_instance{};
        return s_instance;
    }

    TutorialPromptManager(const TutorialPromptManager&) = delete;
    TutorialPromptManager& operator=(const TutorialPromptManager&) = delete;
    TutorialPromptManager(TutorialPromptManager&&) = delete;
    TutorialPromptManager& operator=(TutorialPromptManager&&) = delete;

    // Lifecycle & Scene Transitions
    void ResetRuntimeState() noexcept;
    void ClearAll() noexcept;

    // Component Registration
    void RegisterPrompt(const TutorialPromptEntry& entry) noexcept;
    void UnregisterPrompt(const TutorialPromptComponent* component) noexcept;

    // Trigger Events (Invoked by PhysX onTrigger or Proximity Sphere check)
    void NotifyPlayerEntered(const GameObject* triggerOwner) noexcept;
    void NotifyPlayerExited(const GameObject* triggerOwner) noexcept;

    // Per-Frame Simulation & Post-Tonemap 2D Rendering
    void Update(float dt, const DirectX::XMFLOAT3& playerPos, bool hasPlayer) noexcept;
    void Render(ID3D11DeviceContext* dc, float screenW, float screenH);

    // Cached Shared Font Loader (deduplicates SDF atlases across multiple tutorial triggers in the same scene)
    [[nodiscard]] FontTTF* GetOrLoadFont(std::string_view ttfPath) noexcept;

private:
    struct CachedFont
    {
        std::string              path{};
        std::unique_ptr<FontTTF> font{};
    };

    TutorialPromptManager() noexcept;
    ~TutorialPromptManager();

    void EnsurePrimitiveInitialized() noexcept;

    std::vector<TutorialPromptEntry> m_entries{};
    std::vector<CachedFont>          m_fontCache{};
    std::unique_ptr<Primitive>       m_primitive{};
};