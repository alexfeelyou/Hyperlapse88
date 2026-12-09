#include <algorithm>
#include <cmath>
#include <limits>
#include <PxPhysicsAPI.h>
#include "System/CollisionLayer.h"
#include "System/PhysicsManager.h"
#include "System/TraversalHintManager.h"
#include "Camera.h"
#include "Primitive.h"

namespace
{
    [[nodiscard]] constexpr float SmoothStep(float edge0, float edge1, float x) noexcept
    {
        if (edge1 <= edge0 + 0.0001f)
        {
            return (x >= edge1) ? 1.0f : 0.0f;
        }
        const float t{ std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f) };
        return t * t * (3.0f - (2.0f * t));
    }

    [[nodiscard]] inline float ExpDampAlpha(float speed, float dt) noexcept
    {
        return 1.0f - std::exp(-speed * dt);
    }
}

void TraversalHintManager::RegisterOrUpdateHint(const TraversalHintDesc& desc) noexcept
{
    if (!desc.owner) return;

    for (auto& entry : m_entries)
    {
        if (entry.desc.owner == desc.owner)
        {
            entry.desc = desc;
            return;
        }
    }

    HintEntry newEntry{};
    newEntry.desc = desc;
    m_entries.push_back(newEntry);
}

void TraversalHintManager::UnregisterHint(const GameObject* owner) noexcept
{
    if (!owner) return;

    const auto eraseIt{ std::remove_if(
        m_entries.begin(),
        m_entries.end(),
        [owner](const HintEntry& entry) noexcept
        {
            return entry.desc.owner == owner;
        }
    ) };

    if (eraseIt != m_entries.end())
    {
        m_entries.erase(eraseIt, m_entries.end());
    }
}

void TraversalHintManager::ClearAll() noexcept
{
    m_entries.clear();
    m_pulseTimer = 0.0f;
    m_chainAbortTimer = 0.0f;
}

void TraversalHintManager::ResetRuntimeState() noexcept
{
    m_pulseTimer = 0.0f;
    m_chainAbortTimer = 0.0f;

    for (auto& entry : m_entries)
    {
        entry.currentAlpha = 0.0f;
        entry.occlusionAlpha = 1.0f;
        entry.consumeProgress = 0.0f;
        entry.isCompleted = false;
        entry.isConsuming = false;
    }
}

void TraversalHintManager::ResetAllChains() noexcept
{
    m_chainAbortTimer = 0.0f;

    for (auto& entry : m_entries)
    {
        if (entry.desc.oneShot && entry.isCompleted)
        {
            continue;
        }

        entry.consumeProgress = 0.0f;
        entry.isCompleted = false;
        entry.isConsuming = false;
    }
}

std::int32_t TraversalHintManager::GetActiveSequenceIndexForChain(const std::int32_t chainId) const noexcept
{
    if (chainId <= 0) return 0;

    std::int32_t lowestUncompleted{ (std::numeric_limits<std::int32_t>::max)() };
    for (const auto& entry : m_entries)
    {
        if (entry.desc.chainId == chainId && !entry.isCompleted)
        {
            if (entry.desc.sequenceIndex < lowestUncompleted)
            {
                lowestUncompleted = entry.desc.sequenceIndex;
            }
        }
    }

    return lowestUncompleted;
}

bool TraversalHintManager::IsLineOfSightClear(
    const DirectX::XMFLOAT3& camPos,
    const DirectX::XMFLOAT3& targetPos) const noexcept
{
    auto* const scene{ PhysicsManager::Instance().GetScene() };
    if (!scene) return true;

    const float dx{ targetPos.x - camPos.x };
    const float dy{ targetPos.y - camPos.y };
    const float dz{ targetPos.z - camPos.z };
    const float distSq{ (dx * dx) + (dy * dy) + (dz * dz) };

    // Surface cushion (0.40m) prevents walls from self-occluding markers anchored flush on their surface
    constexpr float surfaceCushion{ 0.40f };
    if (distSq <= (surfaceCushion * surfaceCushion))
    {
        return true;
    }

    const float dist{ std::sqrt(distSq) };
    const float invDist{ 1.0f / dist };

    const physx::PxVec3 origin{ camPos.x, camPos.y, camPos.z };
    const physx::PxVec3 dir{ dx * invDist, dy * invDist, dz * invDist };
    const float maxDist{ dist - surfaceCushion };

    physx::PxRaycastBuffer hitBuffer{};
    physx::PxQueryFilterData filterData{};
    filterData.data.word0 = CollisionLayer::WorldStatic;
    filterData.flags = physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eANY_HIT;

    return !scene->raycast(origin, dir, maxDist, hitBuffer, physx::PxHitFlag::eANY_HIT, filterData);
}

void TraversalHintManager::Update(
    const float dt,
    const DirectX::XMFLOAT3& playerWorldPos,
    const bool isPlayerWallRunning,
    const bool isPlayerGrounded) noexcept
{
    if (m_entries.empty() || dt <= 0.0f) return;

    // Advance global 1.8-second concentric pulse cycle
    constexpr float pulseCycleDuration{ 1.8f };
    m_pulseTimer += dt;
    if (m_pulseTimer >= pulseCycleDuration)
    {
        m_pulseTimer -= pulseCycleDuration;
    }

    // Track whether any active chain is mid-progress while the player is idle on the ground
    bool hasInProgressChain{ false };
    bool isPlayerNearAnyActiveChainNode{ false };

    // Player chest height reference (0.9m above foot pivot) prevents vertical placement mismatch on landing targets
    const DirectX::XMFLOAT3 playerCenter{
        playerWorldPos.x,
        playerWorldPos.y + 0.9f,
        playerWorldPos.z
    };

    for (auto& entry : m_entries)
    {
        const TraversalHintDesc& desc{ entry.desc };

        // Animate quick shrink-fade out upon step completion
        if (entry.isConsuming)
        {
            constexpr float consumeSpeed{ 5.5f }; // ~0.18s clean shrink-fade
            entry.consumeProgress = (std::min)(1.0f, entry.consumeProgress + (consumeSpeed * dt));
            if (entry.consumeProgress >= 1.0f)
            {
                entry.isConsuming = false;
                entry.currentAlpha = 0.0f;
            }
            continue;
        }

        if (entry.isCompleted)
        {
            entry.currentAlpha = 0.0f;
            continue;
        }

        const std::int32_t activeChainStep{
            (desc.chainId > 0) ? GetActiveSequenceIndexForChain(desc.chainId) : 0
        };

        if (desc.chainId > 0 && activeChainStep > 0)
        {
            hasInProgressChain = true;
        }

        // Only evaluate completion and full illumination for standalone nodes or the active chain step.
        // The immediate next step (activeChainStep + 1) renders at subtle preview alpha so the player
        // can read multi-wall / wall-to-platform routes across chasms ahead of time.
        const bool isPrimaryStep{ (desc.chainId <= 0) || (desc.sequenceIndex == activeChainStep) };
        const bool isNextPreviewStep{ (desc.chainId > 0) && (desc.sequenceIndex == (activeChainStep + 1)) };

        if (!isPrimaryStep && !isNextPreviewStep)
        {
            entry.currentAlpha += (0.0f - entry.currentAlpha) * ExpDampAlpha(12.0f, dt);
            continue;
        }

        const float dx{ desc.worldPosition.x - playerCenter.x };
        const float dy{ desc.worldPosition.y - playerCenter.y };
        const float dz{ desc.worldPosition.z - playerCenter.z };
        const float distSq{ (dx * dx) + (dy * dy) + (dz * dz) };
        const float dist{ std::sqrt(distSq) };

        if (isPrimaryStep && dist <= desc.outerFadeRadius)
        {
            isPlayerNearAnyActiveChainNode = true;
        }

        // Completion / Consumption Check (Primary Step Only)
        if (isPrimaryStep)
        {
            bool stepSatisfied{ false };

            if (desc.type == TraversalHintType::WallRun)
            {
                // Consumed once the player actively wall-runs within the marker's capture radius
                if (isPlayerWallRunning && dist <= desc.triggerRadius)
                {
                    stepSatisfied = true;
                }
            }
            else if (desc.type == TraversalHintType::LandingTarget)
            {
                // Consumed once the player touches down on the target platform/object
                const float horizDistSq{ (dx * dx) + (dz * dz) };
                const float maxHorizSq{ desc.triggerRadius * desc.triggerRadius };
                const float maxVertDiff{ desc.triggerRadius + 1.0f };

                if (isPlayerGrounded && horizDistSq <= maxHorizSq && std::abs(dy) <= maxVertDiff)
                {
                    stepSatisfied = true;
                }
            }

            if (stepSatisfied)
            {
                entry.isCompleted = true;
                entry.isConsuming = true;
                entry.consumeProgress = 0.0f;
                continue;
            }
        }

        // Smoothstep distance-based visibility envelope
        const float farFade{ 1.0f - SmoothStep(desc.innerFullRadius, desc.outerFadeRadius, dist) };
        const float nearFade{ SmoothStep(desc.minHideRadius * 0.65f, desc.minHideRadius + 0.45f, dist) };
        const float roleMultiplier{ isPrimaryStep ? 1.0f : 0.48f };
        const float targetAlpha{ farFade * nearFade * roleMultiplier };

        entry.currentAlpha += (targetAlpha - entry.currentAlpha) * ExpDampAlpha(10.0f, dt);
    }

    // Soft Chain Retry Reset: If the player aborted mid-chain, landed safely elsewhere, and walked away,
    // reset the chain back to step 0 so the full route guide is available on their next attempt.
    if (hasInProgressChain && isPlayerGrounded && !isPlayerWallRunning && !isPlayerNearAnyActiveChainNode)
    {
        m_chainAbortTimer += dt;
        if (m_chainAbortTimer >= 1.25f)
        {
            ResetAllChains();
        }
    }
    else
    {
        m_chainAbortTimer = 0.0f;
    }
}

void TraversalHintManager::UpdateEditorPreview(
    const float dt,
    const DirectX::XMFLOAT3& cameraWorldPos) noexcept
{
    if (m_entries.empty()) return;

    const float safeDt{ (dt > 0.0f) ? dt : 0.016f };

    constexpr float pulseCycleDuration{ 1.8f };
    m_pulseTimer += safeDt;
    if (m_pulseTimer >= pulseCycleDuration)
    {
        m_pulseTimer -= pulseCycleDuration;
    }

    for (auto& entry : m_entries)
    {
        const TraversalHintDesc& desc{ entry.desc };

        const float dx{ desc.worldPosition.x - cameraWorldPos.x };
        const float dy{ desc.worldPosition.y - cameraWorldPos.y };
        const float dz{ desc.worldPosition.z - cameraWorldPos.z };
        const float dist{ std::sqrt((dx * dx) + (dy * dy) + (dz * dz)) };

        const float farFade{ 1.0f - SmoothStep(desc.innerFullRadius, desc.outerFadeRadius, dist) };
        const float nearFade{ SmoothStep(desc.minHideRadius * 0.65f, desc.minHideRadius + 0.45f, dist) };
        const float targetAlpha{ farFade * nearFade };

        entry.currentAlpha += (targetAlpha - entry.currentAlpha) * ExpDampAlpha(12.0f, safeDt);
    }
}

void TraversalHintManager::Render(
    Primitive* primitiveBatcher,
    const Camera* activeCamera,
    const float screenWidth,
    const float screenHeight) const noexcept
{
    if (!primitiveBatcher || !activeCamera || m_entries.empty()) return;
    if (screenWidth <= 1.0f || screenHeight <= 1.0f) return;

    const DirectX::XMFLOAT3 camPos{ activeCamera->GetPosition() };
    const DirectX::XMMATRIX matView{ DirectX::XMLoadFloat4x4(&activeCamera->GetView()) };
    const DirectX::XMMATRIX matProj{ DirectX::XMLoadFloat4x4(&activeCamera->GetProjection()) };
    const DirectX::XMMATRIX matViewProj{ DirectX::XMMatrixMultiply(matView, matProj) };

    // Resolution-independent scaling normalized to 1080p vertical height
    const float dpiScale{ screenHeight / 1080.0f };
    const float pulseNorm{ m_pulseTimer / 1.8f };
    const float pulseEase{ 1.0f - ((1.0f - pulseNorm) * (1.0f - pulseNorm)) };

    for (const auto& entry : m_entries)
    {
        if (entry.currentAlpha <= 0.01f && !entry.isConsuming)
        {
            continue;
        }

        const TraversalHintDesc& desc{ entry.desc };

        // Project 3D anchor -> Clip Space
        const DirectX::XMVECTOR worldVec{ DirectX::XMVectorSet(
            desc.worldPosition.x,
            desc.worldPosition.y,
            desc.worldPosition.z,
            1.0f
        ) };
        const DirectX::XMVECTOR clipVec{ DirectX::XMVector4Transform(worldVec, matViewProj) };

        DirectX::XMFLOAT4 clip{};
        DirectX::XMStoreFloat4(&clip, clipVec);

        // Cull markers behind the camera near plane
        if (clip.w <= 0.001f)
        {
            continue;
        }

        const float invW{ 1.0f / clip.w };
        const float ndcX{ clip.x * invW };
        const float ndcY{ clip.y * invW };
        const float ndcZ{ clip.z * invW };

        // Frustum bounds cull with slight screen-edge margin
        if (ndcX < -1.15f || ndcX > 1.15f || ndcY < -1.15f || ndcY > 1.15f || ndcZ < 0.0f || ndcZ > 1.0f)
        {
            continue;
        }

        // Static geometry occlusion check (single raycast per visible on-screen hint)
        if (desc.checkOcclusion && !IsLineOfSightClear(camPos, desc.worldPosition))
        {
            continue;
        }

        const float screenX{ (ndcX + 1.0f) * 0.5f * screenWidth };
        const float screenY{ (1.0f - ndcY) * 0.5f * screenHeight };

        // Compute scale & alpha (shrink-fade on consume, full crisp ring when active)
        float scaleFactor{ 1.0f };
        float finalAlpha{ entry.currentAlpha * desc.color.w };

        if (entry.isConsuming)
        {
            scaleFactor = (std::max)(0.1f, 1.0f - (entry.consumeProgress * 0.65f));
            finalAlpha *= (1.0f - entry.consumeProgress);
        }

        if (finalAlpha <= 0.01f)
        {
            continue;
        }

        const float outerRadius{ desc.ringRadiusPx * dpiScale * scaleFactor };
        const float strokeWidth{ (std::max)(1.2f, desc.ringThicknessPx * dpiScale * scaleFactor) };
        const float innerRadius{ (std::max)(1.0f, outerRadius - strokeWidth) };

        // Primary ring
        primitiveBatcher->Ring(
            screenX,
            screenY,
            innerRadius,
            outerRadius,
            desc.color.x,
            desc.color.y,
            desc.color.z,
            finalAlpha,
            40
        );

        // Subtle outer expanding echo ring on active primary steps
        const std::int32_t activeChainStep{
            (desc.chainId > 0) ? GetActiveSequenceIndexForChain(desc.chainId) : 0
        };
        const bool isPrimaryStep{ (desc.chainId <= 0) || (desc.sequenceIndex == activeChainStep) };

        if (isPrimaryStep && !entry.isConsuming)
        {
            const float echoRadius{ outerRadius + (pulseEase * 9.0f * dpiScale) };
            const float echoAlpha{ finalAlpha * (1.0f - pulseNorm) * 0.42f };
            if (echoAlpha > 0.01f)
            {
                primitiveBatcher->Ring(
                    screenX,
                    screenY,
                    echoRadius - (1.2f * dpiScale),
                    echoRadius,
                    desc.color.x,
                    desc.color.y,
                    desc.color.z,
                    echoAlpha,
                    36
                );
            }
        }
    }
}