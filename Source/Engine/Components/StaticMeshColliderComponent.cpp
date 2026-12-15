#include <algorithm>
#include <imgui.h>
#include "System/Graphics.h"
#include "System/PhysicsManager.h"
#include "System/ShapeRenderer.h"
#include "ComponentRegistry.h"
#include "EditorManager.h"
#include "MeshComponent.h"
#include "StaticMeshColliderComponent.h"

// Constructor injects configuration immediately via the member-initializer list
StaticMeshColliderComponent::StaticMeshColliderComponent(const StaticColliderConfig& config) noexcept
    : m_config{ config }
{}

StaticMeshColliderComponent::~StaticMeshColliderComponent() noexcept
{
    // Release the actor from the physics scene
    if (auto* scene{ PhysicsManager::Instance().GetScene() }; scene && m_physxActor)
    {
        scene->removeActor(*m_physxActor);
        m_physxActor->release();
        m_physxActor = nullptr;
    }
    m_attachedShapes.clear();
}

void StaticMeshColliderComponent::OnAttach(GameObject* owner) noexcept
{
    IComponent::OnAttach(owner);
    // Auto-fit immediately if a model already exists when this component is added
    AutoFitToMesh();
}

void StaticMeshColliderComponent::OnEnable() noexcept
{
    // Re-insert into the spatial BVH tree to re-enable raycasts/sweeps
    if (m_physxActor)
    {
        auto* scene{ PhysicsManager::Instance().GetScene() };
        if (scene && m_physxActor->getScene() == nullptr)
        {
            scene->addActor(*m_physxActor);
        }
    }
}

void StaticMeshColliderComponent::OnDisable() noexcept
{
    // Extract from the spatial BVH tree to completely sever collision
    if (m_physxActor)
    {
        auto* scene{ PhysicsManager::Instance().GetScene() };
        if (scene && m_physxActor->getScene() == scene)
        {
            scene->removeActor(*m_physxActor);
        }
    }
}

void StaticMeshColliderComponent::AutoFitToMesh() noexcept
{
    if (const auto* meshComp = m_owner->GetComponent<MeshComponent>())
    {
        if (const auto model = meshComp->GetModel())
        {
            // Reset rotations and snap to the mathematical center of the model
            m_config.localOffset = model->GetBoundsCenter();
            m_config.localRotation = { 0.0f, 0.0f, 0.0f };
            const float r{ model->GetBoundsRadius() };

            if (m_config.shapeType == ColliderShapeType::Box)
                m_config.proxyExtents = { r, r, r };
            else if (m_config.shapeType == ColliderShapeType::Sphere)
                m_config.proxyExtents.x = r;
            else if (m_config.shapeType == ColliderShapeType::Capsule)
            {
                m_config.proxyExtents.x = r * 0.5f;
                m_config.proxyExtents.y = r;
            }
            RebuildPhysics();
        }
    }
}

void StaticMeshColliderComponent::Update(const float dt)
{
    if (!m_owner) return;

    if (!m_physxActor)
    {
        RebuildPhysics();
        if (!m_physxActor) return;
    }

    const bool isTriangleMesh{ m_config.shapeType == ColliderShapeType::TriangleMesh };
    if (isTriangleMesh && m_attachedShapes.empty())
    {
        if (const auto* meshComp{ m_owner->GetComponent<MeshComponent>() }; meshComp && meshComp->GetModel())
        {
            RebuildPhysics();
            if (!m_physxActor || m_attachedShapes.empty()) return;
        }
    }

    const DirectX::XMFLOAT4X4 worldMatrix{ m_owner->transform.GetWorldMatrix() };
    const DirectX::XMMATRIX matWorld{ DirectX::XMLoadFloat4x4(&worldMatrix) };

    DirectX::XMVECTOR vWorldScale, vWorldRotQuat, vWorldTrans;
    if (!DirectX::XMMatrixDecompose(&vWorldScale, &vWorldRotQuat, &vWorldTrans, matWorld))
    {
        return;
    }

    DirectX::XMFLOAT3 worldPos{};
    DirectX::XMFLOAT4 worldRotQuat{};
    DirectX::XMFLOAT3 worldScale{};
    DirectX::XMStoreFloat3(&worldPos, vWorldTrans);
    DirectX::XMStoreFloat4(&worldRotQuat, vWorldRotQuat);
    DirectX::XMStoreFloat3(&worldScale, vWorldScale);

    worldScale.x = (std::max)(0.0001f, std::abs(worldScale.x));
    worldScale.y = (std::max)(0.0001f, std::abs(worldScale.y));
    worldScale.z = (std::max)(0.0001f, std::abs(worldScale.z));

    const bool isScaleDirty{
        !IsFloatEqual(worldScale.x, m_lastWorldScale.x) ||
        !IsFloatEqual(worldScale.y, m_lastWorldScale.y) ||
        !IsFloatEqual(worldScale.z, m_lastWorldScale.z)
    };

    if (isScaleDirty)
    {
        if (isTriangleMesh || m_attachedShapes.empty())
        {
            RebuildPhysics();
            return;
        }

        // Update primitive shape dimensions in-place so dragging Scale (R) never destroys/recreates the PhysX actor
        physx::PxShape* const shape{ m_attachedShapes[0] };
        switch (m_config.shapeType)
        {
        case ColliderShapeType::Box:
        {
            const float hX{ (std::max)(0.001f, m_config.proxyExtents.x * worldScale.x * 0.5f) };
            const float hY{ (std::max)(0.001f, m_config.proxyExtents.y * worldScale.y * 0.5f) };
            const float hZ{ (std::max)(0.001f, m_config.proxyExtents.z * worldScale.z * 0.5f) };
            shape->setGeometry(physx::PxBoxGeometry{ hX, hY, hZ });
            break;
        }
        case ColliderShapeType::Sphere:
        {
            const float radius{ (std::max)(0.001f, m_config.proxyExtents.x * worldScale.x) };
            shape->setGeometry(physx::PxSphereGeometry{ radius });
            break;
        }
        case ColliderShapeType::Capsule:
        {
            const float radius{ (std::max)(0.001f, m_config.proxyExtents.x * worldScale.x) };
            const float halfHeight{ (std::max)(0.001f, m_config.proxyExtents.y * worldScale.y * 0.5f) };
            shape->setGeometry(physx::PxCapsuleGeometry{ radius, halfHeight });
            break;
        }
        default:
            break;
        }

        m_lastWorldScale = worldScale;
    }

    const bool isPoseDirty{
        !IsFloatEqual(worldPos.x, m_lastWorldPos.x) ||
        !IsFloatEqual(worldPos.y, m_lastWorldPos.y) ||
        !IsFloatEqual(worldPos.z, m_lastWorldPos.z) ||
        !IsFloatEqual(worldRotQuat.x, m_lastWorldRotQuat.x) ||
        !IsFloatEqual(worldRotQuat.y, m_lastWorldRotQuat.y) ||
        !IsFloatEqual(worldRotQuat.z, m_lastWorldRotQuat.z) ||
        !IsFloatEqual(worldRotQuat.w, m_lastWorldRotQuat.w)
    };

    if (isPoseDirty)
    {
        const physx::PxTransform newPose{
            physx::PxVec3{ worldPos.x, worldPos.y, worldPos.z },
            physx::PxQuat{ worldRotQuat.x, worldRotQuat.y, worldRotQuat.z, worldRotQuat.w }
        };

        m_physxActor->setGlobalPose(newPose);

        m_lastWorldPos = worldPos;
        m_lastWorldRotQuat = worldRotQuat;
    }
}

void StaticMeshColliderComponent::ApplyFilterData(physx::PxShape* shape) const noexcept
{
    // Assign collision layers and masks to the physical shape.
    // PxFilterData packs 4 words. We use word0 for 'my layer' and word1 for 'layers I hit'.
    // This allows the engine's broad-phase to cull collision pairs instantly via bitwise AND, bypassing expensive AABB checks.
    physx::PxFilterData filterData{};
    filterData.word0 = m_config.layer;
    filterData.word1 = m_config.collidesWith;

    shape->setSimulationFilterData(filterData);
    shape->setQueryFilterData(filterData); // Allows camera sweeps to read the layer mask

    // If marked as a trigger, disable solid collision and flag it for overlap events
    if (m_config.isTrigger)
    {
        shape->setFlag(physx::PxShapeFlag::eSIMULATION_SHAPE, false);
        shape->setFlag(physx::PxShapeFlag::eTRIGGER_SHAPE, true);
    }
}

void StaticMeshColliderComponent::RebuildPhysics() noexcept
{
    if (!m_owner) return;

    auto* physics{ PhysicsManager::Instance().GetPhysics() };
    auto* scene{ PhysicsManager::Instance().GetScene() };
    auto* material{ PhysicsManager::Instance().GetDefaultMaterial() };

    if (!physics || !scene || !material) return;

    if (m_physxActor)
    {
        scene->removeActor(*m_physxActor);
        m_physxActor->release();
        m_physxActor = nullptr;
    }
    m_attachedShapes.clear();

    const DirectX::XMFLOAT4X4 worldMatrix{ m_owner->transform.GetWorldMatrix() };
    const DirectX::XMMATRIX matWorld{ DirectX::XMLoadFloat4x4(&worldMatrix) };

    DirectX::XMVECTOR vWorldScale, vWorldRotQuat, vWorldTrans;
    if (!DirectX::XMMatrixDecompose(&vWorldScale, &vWorldRotQuat, &vWorldTrans, matWorld))
    {
        return;
    }

    DirectX::XMFLOAT3 worldPos{};
    DirectX::XMFLOAT4 worldRotQuat{};
    DirectX::XMFLOAT3 worldScale{};
    DirectX::XMStoreFloat3(&worldPos, vWorldTrans);
    DirectX::XMStoreFloat4(&worldRotQuat, vWorldRotQuat);
    DirectX::XMStoreFloat3(&worldScale, vWorldScale);

    worldScale.x = (std::max)(0.0001f, std::abs(worldScale.x));
    worldScale.y = (std::max)(0.0001f, std::abs(worldScale.y));
    worldScale.z = (std::max)(0.0001f, std::abs(worldScale.z));

    m_physxActor = physics->createRigidStatic(physx::PxTransform{
        physx::PxVec3{ worldPos.x, worldPos.y, worldPos.z },
        physx::PxQuat{ worldRotQuat.x, worldRotQuat.y, worldRotQuat.z, worldRotQuat.w }
        });
    if (m_physxActor)
    {
        m_physxActor->userData = m_owner;
    }

    // Identify if this is a Triangle Mesh
    const bool isTriangleMesh{ m_config.shapeType == ColliderShapeType::TriangleMesh };

    // Hard-lock local rotation to zero for Triangle Meshes to prevent dislocation
    const DirectX::XMVECTOR localQ = isTriangleMesh
        ? DirectX::XMQuaternionIdentity()
        : DirectX::XMQuaternionRotationRollPitchYaw(
            DirectX::XMConvertToRadians(m_config.localRotation.x),
            DirectX::XMConvertToRadians(m_config.localRotation.y),
            DirectX::XMConvertToRadians(m_config.localRotation.z)
        );

    DirectX::XMFLOAT4 localQF{};
    DirectX::XMStoreFloat4(&localQF, localQ);

    // Hard-lock local offset to zero for Triangle Meshes
    const physx::PxTransform relativePose{
        isTriangleMesh ? physx::PxVec3{ 0.0f, 0.0f, 0.0f } : physx::PxVec3{ m_config.localOffset.x, m_config.localOffset.y, m_config.localOffset.z },
        physx::PxQuat{ localQF.x, localQF.y, localQF.z, localQF.w }
    };

    physx::PxShape* primaryShape{ nullptr };

    switch (m_config.shapeType)
    {
    case ColliderShapeType::Box:
    {
        const float hX{ (std::max)(0.001f, m_config.proxyExtents.x * worldScale.x * 0.5f) };
        const float hY{ (std::max)(0.001f, m_config.proxyExtents.y * worldScale.y * 0.5f) };
        const float hZ{ (std::max)(0.001f, m_config.proxyExtents.z * worldScale.z * 0.5f) };
        primaryShape = physics->createShape(physx::PxBoxGeometry{ hX, hY, hZ }, *material);
        primaryShape->setLocalPose(relativePose);
        break;
    }
    case ColliderShapeType::Sphere:
    {
        const float radius{ (std::max)(0.001f, m_config.proxyExtents.x * worldScale.x) };
        primaryShape = physics->createShape(physx::PxSphereGeometry{ radius }, *material);
        primaryShape->setLocalPose(relativePose);
        break;
    }
    case ColliderShapeType::Capsule:
    {
        const float radius{ (std::max)(0.001f, m_config.proxyExtents.x * worldScale.x) };
        const float halfHeight{ (std::max)(0.001f, m_config.proxyExtents.y * worldScale.y * 0.5f) };
        primaryShape = physics->createShape(physx::PxCapsuleGeometry{ radius, halfHeight }, *material);

        const physx::PxTransform uprightPose{
            physx::PxVec3{ 0.0f, 0.0f, 0.0f },
            physx::PxQuat{ DirectX::XM_PIDIV2, physx::PxVec3{ 0.0f, 0.0f, 1.0f } }
        };
        primaryShape->setLocalPose(relativePose * uprightPose);
        break;
    }
    case ColliderShapeType::TriangleMesh:
    {
        const auto* meshComp{ m_owner->GetComponent<MeshComponent>() };
        if (meshComp && meshComp->GetModel())
        {
            const auto& cookedMeshes{ PhysicsManager::Instance().GetOrCreateTriangleMeshes(meshComp->GetModel().get()) };
            const physx::PxMeshScale pxScale{
                physx::PxVec3{ worldScale.x, worldScale.y, worldScale.z },
                physx::PxQuat{ physx::PxIdentity }
            };

            for (auto* triMesh : cookedMeshes)
            {
                if (physx::PxShape * subShape{ physics->createShape(physx::PxTriangleMeshGeometry{ triMesh, pxScale }, *material) })
                {
                    ApplyFilterData(subShape);
                    subShape->setLocalPose(relativePose);
                    m_physxActor->attachShape(*subShape);
                    m_attachedShapes.push_back(subShape);
                    subShape->release();
                }
            }
        }
        break;
    }
    }

    if (primaryShape)
    {
        ApplyFilterData(primaryShape);
        m_physxActor->attachShape(*primaryShape);
        m_attachedShapes.push_back(primaryShape);
        primaryShape->release();
    }

    // Only insert into the live physics scene if the GameObject is actively checked on
    if (!m_attachedShapes.empty() && m_owner->IsActive())
    {
        scene->addActor(*m_physxActor);
    }

    m_lastWorldPos = worldPos;
    m_lastWorldRotQuat = worldRotQuat;
    m_lastWorldScale = worldScale;
}

void StaticMeshColliderComponent::Render(ModelRenderer* renderer)
{
}

void StaticMeshColliderComponent::DrawGizmo(const GizmoContext& ctx) noexcept
{
    // Trigger volumes render their own dedicated wireframe in GizmoCategory::Triggers
    if (m_config.isTrigger) return;

    // Fast-fail if Static Physics Gizmos are toggled off
    if (!(ctx.categoryMask & static_cast<std::uint32_t>(GizmoCategory::StaticPhysics))) return;

    if (!m_owner || !ctx.shapes || m_attachedShapes.empty() || !m_physxActor) return;

    const Transform& t{ m_owner->transform };
    constexpr DirectX::XMFLOAT4 debugColor{ 0.2f, 1.0f, 0.2f, 0.4f };

    const DirectX::XMFLOAT4X4 worldFloat4x4{ t.GetWorldMatrix() };
    const DirectX::XMMATRIX objWorld{ DirectX::XMLoadFloat4x4(&worldFloat4x4) };

    const bool isTriangleMesh{ m_config.shapeType == ColliderShapeType::TriangleMesh };

    const DirectX::XMMATRIX locScale{ DirectX::XMMatrixScaling(1.0f, 1.0f, 1.0f) };

    const DirectX::XMMATRIX locRot = isTriangleMesh ? DirectX::XMMatrixIdentity() : DirectX::XMMatrixRotationRollPitchYaw(
        DirectX::XMConvertToRadians(m_config.localRotation.x),
        DirectX::XMConvertToRadians(m_config.localRotation.y),
        DirectX::XMConvertToRadians(m_config.localRotation.z));

    const DirectX::XMMATRIX locTrans = isTriangleMesh ? DirectX::XMMatrixIdentity() : DirectX::XMMatrixTranslation(m_config.localOffset.x, m_config.localOffset.y, m_config.localOffset.z);

    const DirectX::XMMATRIX compWorld{ locScale * locRot * locTrans * objWorld };

    DirectX::XMVECTOR vScale, vRotQuat, vTrans;
    DirectX::XMMatrixDecompose(&vScale, &vRotQuat, &vTrans, compWorld);

    DirectX::XMFLOAT3 wPos, wRot, wScale;
    DirectX::XMStoreFloat3(&wPos, vTrans);
    DirectX::XMStoreFloat3(&wScale, vScale);
    wScale.x = std::abs(wScale.x);
    wScale.y = std::abs(wScale.y);
    wScale.z = std::abs(wScale.z);

    const DirectX::XMFLOAT4X4 mRot{ [&]() {
        DirectX::XMFLOAT4X4 temp;
        DirectX::XMStoreFloat4x4(&temp, DirectX::XMMatrixRotationQuaternion(vRotQuat));
        return temp;
    }() };

    wRot.x = asinf(std::clamp(-mRot._32, -1.0f, 1.0f));
    if (cosf(wRot.x) > 0.0001f) {
        wRot.y = atan2f(mRot._31, mRot._33);
        wRot.z = atan2f(mRot._12, mRot._22);
    }
    else {
        wRot.y = atan2f(-mRot._13, mRot._11);
        wRot.z = 0.0f;
    }

    switch (m_config.shapeType)
    {
    case ColliderShapeType::Box:
    {
        const DirectX::XMFLOAT3 halfExtents{
            (std::max)(0.001f, m_config.proxyExtents.x * wScale.x * 0.5f),
            (std::max)(0.001f, m_config.proxyExtents.y * wScale.y * 0.5f),
            (std::max)(0.001f, m_config.proxyExtents.z * wScale.z * 0.5f)
        };
        ctx.shapes->DrawBox(wPos, wRot, halfExtents, debugColor);
        break;
    }
    case ColliderShapeType::Sphere:
    {
        const float radius{ (std::max)(0.001f, m_config.proxyExtents.x * wScale.x) };
        ctx.shapes->DrawSphere(wPos, radius, debugColor);
        break;
    }
    case ColliderShapeType::Capsule:
    {
        const float radius{ (std::max)(0.001f, m_config.proxyExtents.x * wScale.x) };
        const float height{ (std::max)(0.001f, m_config.proxyExtents.y * wScale.y) };

        DirectX::XMFLOAT4X4 transformMatrix{};
        DirectX::XMStoreFloat4x4(&transformMatrix, compWorld);
        ctx.shapes->DrawCapsule(transformMatrix, radius, height, debugColor);
        break;
    }
    case ColliderShapeType::TriangleMesh:
    {
        for (physx::PxShape* shape : m_attachedShapes)
        {
            if (!shape || shape->getGeometry().getType() != physx::PxGeometryType::eTRIANGLEMESH) continue;

            const physx::PxTriangleMeshGeometry& geom = static_cast<const physx::PxTriangleMeshGeometry&>(shape->getGeometry());

            const physx::PxTriangleMesh* triMesh{ geom.triangleMesh };
            const physx::PxU32 triCount{ triMesh->getNbTriangles() };
            const physx::PxVec3* vertices{ triMesh->getVertices() };
            const void* indices{ triMesh->getTriangles() };

            const bool has16Bit{ (triMesh->getTriangleMeshFlags() & physx::PxTriangleMeshFlag::e16_BIT_INDICES) == physx::PxTriangleMeshFlag::e16_BIT_INDICES };

            const physx::PxTransform globalPose{ m_physxActor->getGlobalPose() * shape->getLocalPose() };
            const physx::PxMeshScale pxScale{ geom.scale };

            for (physx::PxU32 i{ 0 }; i < triCount; ++i)
            {
                physx::PxU32 i0, i1, i2;
                if (has16Bit)
                {
                    const auto* idx = reinterpret_cast<const physx::PxU16*>(indices) + (i * 3);
                    i0 = idx[0]; i1 = idx[1]; i2 = idx[2];
                }
                else
                {
                    const auto* idx = reinterpret_cast<const physx::PxU32*>(indices) + (i * 3);
                    i0 = idx[0]; i1 = idx[1]; i2 = idx[2];
                }

                const physx::PxVec3 v0{ globalPose.transform(pxScale.transform(vertices[i0])) };
                const physx::PxVec3 v1{ globalPose.transform(pxScale.transform(vertices[i1])) };
                const physx::PxVec3 v2{ globalPose.transform(pxScale.transform(vertices[i2])) };

                ctx.shapes->DrawLine({ v0.x, v0.y, v0.z }, { v1.x, v1.y, v1.z }, debugColor);
                ctx.shapes->DrawLine({ v1.x, v1.y, v1.z }, { v2.x, v2.y, v2.z }, debugColor);
                ctx.shapes->DrawLine({ v2.x, v2.y, v2.z }, { v0.x, v0.y, v0.z }, debugColor);
            }
        }
        break;
    }
    }
}

void StaticMeshColliderComponent::Serialize(nlohmann::json& json) const
{
    json["ShapeType"] = static_cast<int>(m_config.shapeType);
    json["Layer"] = m_config.layer;
    json["CollidesWith"] = m_config.collidesWith;

    // Bounds Extents
    json["ProxyExtX"] = m_config.proxyExtents.x;
    json["ProxyExtY"] = m_config.proxyExtents.y;
    json["ProxyExtZ"] = m_config.proxyExtents.z;

    // Gizmo Local Offsets
    json["LocalOffsetX"] = m_config.localOffset.x;
    json["LocalOffsetY"] = m_config.localOffset.y;
    json["LocalOffsetZ"] = m_config.localOffset.z;

    json["LocalRotX"] = m_config.localRotation.x;
    json["LocalRotY"] = m_config.localRotation.y;
    json["LocalRotZ"] = m_config.localRotation.z;

    json["IsTrigger"] = m_config.isTrigger;
}

void StaticMeshColliderComponent::Deserialize(const nlohmann::json& json)
{
    m_config.shapeType = static_cast<ColliderShapeType>(json.value("ShapeType", static_cast<int>(ColliderShapeType::Box)));
    m_config.layer = json.value("Layer", CollisionLayer::WorldStatic);
    m_config.collidesWith = json.value("CollidesWith", CollisionLayer::All);

    m_config.proxyExtents = {
        json.value("ProxyExtX", 1.0f),
        json.value("ProxyExtY", 1.0f),
        json.value("ProxyExtZ", 1.0f)
    };

    m_config.localOffset = {
        json.value("LocalOffsetX", 0.0f),
        json.value("LocalOffsetY", 0.0f),
        json.value("LocalOffsetZ", 0.0f)
    };

    m_config.localRotation = {
        json.value("LocalRotX", 0.0f),
        json.value("LocalRotY", 0.0f),
        json.value("LocalRotZ", 0.0f)
    };

    m_config.isTrigger = json.value("IsTrigger", false);

    RebuildPhysics();
}

void StaticMeshColliderComponent::DrawInspector()
{
    ImGui::TextDisabled("Static Physics Proxy");
    ImGui::Separator();

    const bool isTriangleMesh{ m_config.shapeType == ColliderShapeType::TriangleMesh };

    if (!isTriangleMesh)
    {
        // Manual user trigger for auto-fitting
        if (ImGui::Button("Fit to Mesh", ImVec2{ -1.0f, 30.0f }))
        {
            AutoFitToMesh();
        }
    }

    ImGui::Spacing();

    int shapeTypeAsInt{ static_cast<int>(m_config.shapeType) };
    const char* shapeNames[]{ "Box", "Sphere", "Capsule", "TriangleMesh" };

    if (ImGui::Combo("Proxy Type", &shapeTypeAsInt, shapeNames, IM_ARRAYSIZE(shapeNames)))
    {
        m_config.shapeType = static_cast<ColliderShapeType>(shapeTypeAsInt);

        // Clean the dirty offsets when switching to Triangle Mesh so it fits perfectly again
        if (m_config.shapeType == ColliderShapeType::TriangleMesh)
        {
            m_config.localOffset = { 0.0f, 0.0f, 0.0f };
            m_config.localRotation = { 0.0f, 0.0f, 0.0f };
        }
        RebuildPhysics();
    }

    if (!isTriangleMesh)
    {
        if (ImGui::DragFloat3("Proxy Extents", &m_config.proxyExtents.x, 0.1f, 0.001f, 100.0f)) RebuildPhysics();
        if (ImGui::DragFloat3("Local Offset", &m_config.localOffset.x, 0.05f)) RebuildPhysics();
        if (ImGui::DragFloat3("Local Rotation", &m_config.localRotation.x, 0.5f)) RebuildPhysics();
    }
}

// Automatically register component with dynamic factory
REGISTER_COMPONENT(StaticMeshColliderComponent)