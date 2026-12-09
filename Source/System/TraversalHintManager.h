#pragma once

#include <cstdint>
#include <DirectXMath.h>
#include <vector>

class Camera;
class GameObject;
class Primitive;

// Distinguishes wall-run attachment guides from specific platform/object landing targets
enum class TraversalHintType : std::uint8_t
{
    WallRun = 0,
    LandingTarget = 1
};

// Static configuration synchronized from TraversalHintComponent
struct TraversalHintDesc
{
    const GameObject* owner{ nullptr };
    DirectX::XMFLOAT3 worldPosition{ 0.0f, 0.0f, 0.0f };
    TraversalHintType type{ TraversalHintType::WallRun };

    // Chain sequencing: chainId == 0 behaves as an independent standalone marker.
    // chainId > 0 groups markers into an ordered traversal route (sequenceIndex 0 -> 1 -> 2...).
    std::int32_t chainId{ 0 };
    std::int32_t sequenceIndex{ 0 };

    // Distance thresholds (meters)
    float outerFadeRadius{ 24.0f };   // Distance where marker begins fading in
    float innerFullRadius{ 16.0f };   // Distance where marker reaches full alpha
    float minHideRadius{ 1.1f };      // Distance where marker fades out to avoid obstructing player
    float triggerRadius{ 3.5f };      // Capture radius to complete/consume this step

    // Visual styling (screen-space pixels at 1080p reference)
    float ringRadiusPx{ 11.0f };
    float ringThicknessPx{ 2.2f };
    DirectX::XMFLOAT4 color{ 0.96f, 0.96f, 0.94f, 0.92f };

    // Behavior flags
    bool oneShot{ false };            // If true, stays hidden once completed; if false, resets on retry/respawn
    bool checkOcclusion{ true };      // Raycasts against WorldStatic so cliffs/walls hide occluded markers
};

// Centralized Data-Oriented Runtime Manager for Diegetic Environmental Traversal Guidance
class TraversalHintManager final
{
public:
    [[nodiscard]] static TraversalHintManager& Instance() noexcept
    {
        static TraversalHintManager s_instance{};
        return s_instance;
    }

    TraversalHintManager(const TraversalHintManager&) = delete;
    TraversalHintManager& operator=(const TraversalHintManager&) = delete;
    TraversalHintManager(TraversalHintManager&&) = delete;
    TraversalHintManager& operator=(TraversalHintManager&&) = delete;

    // Lifecycle & Scene Synchronization 
    void RegisterOrUpdateHint(const TraversalHintDesc& desc) noexcept;
    void UnregisterHint(const GameObject* owner) noexcept;
    void ClearAll() noexcept;

    // Resets runtime progression (completed flags, fade states, pulse timers)
    void ResetRuntimeState() noexcept;

    // Resets non-oneShot chains back to sequenceIndex 0 (called on player fall/respawn)
    void ResetAllChains() noexcept;

    // Hot Per-Frame Simulation (Play Mode)
    void Update(
        float dt,
        const DirectX::XMFLOAT3& playerWorldPos,
        bool isPlayerWallRunning,
        bool isPlayerGrounded) noexcept;

    // Non-destructive Edit-Mode Preview driven by the Free Camera position
    void UpdateEditorPreview(
        float dt,
        const DirectX::XMFLOAT3& cameraWorldPos) noexcept;

    // Post-Tonemap LDR 2D Screen-Space Projection & Ring Batching
    void Render(
        Primitive* primitiveBatcher,
        const Camera* activeCamera,
        float screenWidth,
        float screenHeight) const noexcept;

    // Read-only access for Editor Gizmo chain tether visualization
    struct HintEntry
    {
        TraversalHintDesc desc{};
        float currentAlpha{ 0.0f };
        float occlusionAlpha{ 1.0f };
        float consumeProgress{ 0.0f }; // 0.0 = active, -> 1.0 = shrinking/fading out on completion
        bool  isCompleted{ false };
        bool  isConsuming{ false };
    };

    [[nodiscard]] const std::vector<HintEntry>& GetEntries() const noexcept { return m_entries; }

private:
    TraversalHintManager() = default;
    ~TraversalHintManager() = default;

    [[nodiscard]] std::int32_t GetActiveSequenceIndexForChain(std::int32_t chainId) const noexcept;
    [[nodiscard]] bool IsLineOfSightClear(
        const DirectX::XMFLOAT3& camPos,
        const DirectX::XMFLOAT3& targetPos) const noexcept;

    std::vector<HintEntry> m_entries{};
    float m_pulseTimer{ 0.0f };
    float m_chainAbortTimer{ 0.0f };
};