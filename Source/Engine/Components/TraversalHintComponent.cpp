#include <algorithm>
#include <imgui.h>
#include "System/ShapeRenderer.h"
#include "ComponentRegistry.h"
#include "EditorManager.h"
#include "GameObject.h"
#include "TraversalHintComponent.h"

TraversalHintComponent::~TraversalHintComponent()
{
    if (m_owner)
    {
        TraversalHintManager::Instance().UnregisterHint(m_owner);
    }
}

void TraversalHintComponent::OnAttach(GameObject* owner) noexcept
{
    IComponent::OnAttach(owner);
    SyncWithManager();
}

void TraversalHintComponent::OnEnable() noexcept
{
    SyncWithManager();
}

void TraversalHintComponent::OnDisable() noexcept
{
    if (m_owner)
    {
        TraversalHintManager::Instance().UnregisterHint(m_owner);
    }
}

void TraversalHintComponent::SyncWithManager() noexcept
{
    if (!m_owner) return;

    if (!m_owner->IsActive())
    {
        TraversalHintManager::Instance().UnregisterHint(m_owner);
        return;
    }

    const DirectX::XMFLOAT4X4 worldMat{ m_owner->transform.GetWorldMatrix() };

    TraversalHintDesc desc{};
    desc.owner = m_owner;
    desc.worldPosition = { worldMat._41, worldMat._42, worldMat._43 };
    desc.type = m_hintType;
    desc.chainId = m_chainId;
    desc.sequenceIndex = m_sequenceIndex;
    desc.outerFadeRadius = m_outerFadeRadius;
    desc.innerFullRadius = m_innerFullRadius;
    desc.minHideRadius = m_minHideRadius;
    desc.triggerRadius = m_triggerRadius;
    desc.ringRadiusPx = m_ringRadiusPx;
    desc.ringThicknessPx = m_ringThicknessPx;
    desc.color = m_color;
    desc.oneShot = m_oneShot;
    desc.checkOcclusion = m_checkOcclusion;

    TraversalHintManager::Instance().RegisterOrUpdateHint(desc);
}

void TraversalHintComponent::DrawGizmo(const GizmoContext& ctx) noexcept
{
    if (!m_owner || !ctx.shapes) return;

    // Keep world coordinates synchronized while drags the marker in Edit Mode
    SyncWithManager();

    const bool isSelected{ EditorManager::Instance().IsObjectSelected(m_owner) };
    const bool categoryVisible{ (ctx.categoryMask & static_cast<std::uint32_t>(GizmoCategory::Navigation)) != 0 };

    if (!isSelected && (!m_showGizmo || !categoryVisible))
    {
        return;
    }

    const DirectX::XMFLOAT4X4 worldMat{ m_owner->transform.GetWorldMatrix() };
    const DirectX::XMFLOAT3 worldPos{ worldMat._41, worldMat._42, worldMat._43 };

    const DirectX::XMFLOAT4 coreColor{ isSelected
        ? DirectX::XMFLOAT4{ 1.0f, 0.90f, 0.15f, 1.0f }   // Bright Gold when selected
        : (m_hintType == TraversalHintType::WallRun
            ? DirectX::XMFLOAT4{ 0.25f, 0.95f, 1.0f, 0.90f }  // Cyan for Wall-Run guides
            : DirectX::XMFLOAT4{ 0.35f, 1.0f, 0.45f, 0.90f }) // Emerald for Landing Targets
    };

    // Draw anchor point & capture radius sphere
    ctx.shapes->DrawSphere(worldPos, 0.22f, coreColor);

    const DirectX::XMFLOAT4 captureColor{ coreColor.x, coreColor.y, coreColor.z, isSelected ? 0.45f : 0.20f };
    ctx.shapes->DrawSphere(worldPos, m_triggerRadius, captureColor);

    // Draw directional tether line to the next sequential node in the same chain
    if (m_chainId > 0)
    {
        const auto& entries{ TraversalHintManager::Instance().GetEntries() };
        const TraversalHintDesc* nextStep{ nullptr };
        std::int32_t bestNextIdx{ 0 };

        for (const auto& entry : entries)
        {
            if (entry.desc.chainId == m_chainId && entry.desc.sequenceIndex > m_sequenceIndex)
            {
                if (!nextStep || entry.desc.sequenceIndex < bestNextIdx)
                {
                    nextStep = &entry.desc;
                    bestNextIdx = entry.desc.sequenceIndex;
                }
            }
        }

        if (nextStep)
        {
            const DirectX::XMFLOAT4 tetherColor{ 1.0f, 0.85f, 0.25f, isSelected ? 0.95f : 0.55f };
            ctx.shapes->DrawLine(worldPos, nextStep->worldPosition, tetherColor);
        }
    }
}

void TraversalHintComponent::DrawInspector()
{
    ImGui::TextDisabled("Environmental Traversal Guidance");
    ImGui::Separator();

    bool changed{ false };

    static constexpr const char* s_typeNames[]{ "Wall Run Guide", "Landing / Object Target" };
    int currentType{ static_cast<int>(m_hintType) };
    if (ImGui::Combo("Guidance Type", &currentType, s_typeNames, 2))
    {
        m_hintType = static_cast<TraversalHintType>(currentType);
        changed = true;
    }

    ImGui::Spacing();
    ImGui::TextDisabled("CHAIN SEQUENCING");
    if (ImGui::InputInt("Chain ID (0 = Solo)", &m_chainId))
    {
        m_chainId = (std::max)(0, m_chainId);
        changed = true;
    }
    ImGui::BeginDisabled(m_chainId == 0);
    if (ImGui::InputInt("Sequence Step", &m_sequenceIndex))
    {
        m_sequenceIndex = (std::max)(0, m_sequenceIndex);
        changed = true;
    }
    ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::TextDisabled("PROXIMITY & CAPTURE RADII");
    changed |= ImGui::DragFloat("Outer Fade Radius", &m_outerFadeRadius, 0.25f, 2.0f, 100.0f, "%.1f m");
    changed |= ImGui::DragFloat("Inner Full Radius", &m_innerFullRadius, 0.25f, 1.0f, m_outerFadeRadius, "%.1f m");
    changed |= ImGui::DragFloat("Min Hide Radius", &m_minHideRadius, 0.05f, 0.1f, 5.0f, "%.2f m");
    changed |= ImGui::DragFloat("Trigger Capture Radius", &m_triggerRadius, 0.1f, 0.5f, 15.0f, "%.2f m");

    ImGui::Spacing();
    ImGui::TextDisabled("SCREEN RING VISUALS (1080P REF)");
    changed |= ImGui::DragFloat("Ring Radius (px)", &m_ringRadiusPx, 0.2f, 4.0f, 48.0f, "%.1f px");
    changed |= ImGui::DragFloat("Ring Stroke (px)", &m_ringThicknessPx, 0.1f, 1.0f, 10.0f, "%.1f px");
    changed |= ImGui::ColorEdit4("Ring Color", &m_color.x);

    ImGui::Spacing();
    ImGui::TextDisabled("BEHAVIOR & EDITOR");
    changed |= ImGui::Checkbox("One-Shot Tutorial (Hide After First Clear)", &m_oneShot);
    changed |= ImGui::Checkbox("Static Wall Occlusion Raycast", &m_checkOcclusion);
    ImGui::Checkbox("Show Editor Gizmo", &m_showGizmo);

    if (changed)
    {
        SyncWithManager();
    }
}

void TraversalHintComponent::Serialize(nlohmann::json& outJson) const
{
    outJson["HintType"] = static_cast<int>(m_hintType);
    outJson["ChainId"] = m_chainId;
    outJson["SequenceIndex"] = m_sequenceIndex;
    outJson["OuterFadeRadius"] = m_outerFadeRadius;
    outJson["InnerFullRadius"] = m_innerFullRadius;
    outJson["MinHideRadius"] = m_minHideRadius;
    outJson["TriggerRadius"] = m_triggerRadius;
    outJson["RingRadiusPx"] = m_ringRadiusPx;
    outJson["RingThicknessPx"] = m_ringThicknessPx;
    outJson["Color"] = { m_color.x, m_color.y, m_color.z, m_color.w };
    outJson["OneShot"] = m_oneShot;
    outJson["CheckOcclusion"] = m_checkOcclusion;
    outJson["ShowGizmo"] = m_showGizmo;
}

void TraversalHintComponent::Deserialize(const nlohmann::json& inJson)
{
    m_hintType = static_cast<TraversalHintType>(inJson.value("HintType", 0));
    m_chainId = inJson.value("ChainId", 0);
    m_sequenceIndex = inJson.value("SequenceIndex", 0);
    m_outerFadeRadius = inJson.value("OuterFadeRadius", 24.0f);
    m_innerFullRadius = inJson.value("InnerFullRadius", 16.0f);
    m_minHideRadius = inJson.value("MinHideRadius", 1.1f);
    m_triggerRadius = inJson.value("TriggerRadius", 3.5f);
    m_ringRadiusPx = inJson.value("RingRadiusPx", 11.0f);
    m_ringThicknessPx = inJson.value("RingThicknessPx", 2.2f);

    if (inJson.contains("Color") && inJson["Color"].is_array() && inJson["Color"].size() >= 4)
    {
        m_color = {
            inJson["Color"][0].get<float>(),
            inJson["Color"][1].get<float>(),
            inJson["Color"][2].get<float>(),
            inJson["Color"][3].get<float>()
        };
    }

    m_oneShot = inJson.value("OneShot", false);
    m_checkOcclusion = inJson.value("CheckOcclusion", true);
    m_showGizmo = inJson.value("ShowGizmo", true);

    SyncWithManager();
}

REGISTER_COMPONENT(TraversalHintComponent)