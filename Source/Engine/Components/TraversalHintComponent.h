#pragma once

#include <cstdint>
#include <DirectXMath.h>
#include <json.hpp>
#include "System/TraversalHintManager.h"
#include "IComponent.h"

// Level-authoring component that places a diegetic traversal circle marker
// (wall-run guide or platform landing indicator) and syncs it with TraversalHintManager.
class TraversalHintComponent final : public IComponent
{
public:
    TraversalHintComponent() noexcept = default;
    ~TraversalHintComponent() override;

    TraversalHintComponent(const TraversalHintComponent&) = delete;
    TraversalHintComponent& operator=(const TraversalHintComponent&) = delete;

    void OnAttach(GameObject* owner) noexcept override;
    void OnEnable() noexcept override;
    void OnDisable() noexcept override;

    void DrawGizmo(const GizmoContext& ctx) noexcept override;
    void DrawInspector() override;

    void Serialize(nlohmann::json& outJson) const override;
    void Deserialize(const nlohmann::json& inJson) override;

    [[nodiscard]] const char* GetTypeName() const noexcept override { return "TraversalHintComponent"; }

private:
    void SyncWithManager() noexcept;

    TraversalHintType m_hintType{ TraversalHintType::WallRun };
    std::int32_t      m_chainId{ 0 };
    std::int32_t      m_sequenceIndex{ 0 };

    float m_outerFadeRadius{ 24.0f };
    float m_innerFullRadius{ 16.0f };
    float m_minHideRadius{ 1.1f };
    float m_triggerRadius{ 3.5f };

    float m_ringRadiusPx{ 11.0f };
    float m_ringThicknessPx{ 2.2f };
    DirectX::XMFLOAT4 m_color{ 0.96f, 0.96f, 0.94f, 0.92f };

    bool m_oneShot{ false };
    bool m_checkOcclusion{ true };
    bool m_showGizmo{ true };
};