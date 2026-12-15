#include <algorithm>
#include <cassert>
#include <DirectXMath.h>
#include "CollisionLayer.h"
#include "GameObject.h"
#include "Model.h"
#include "PhysicsManager.h"
#include "RespawnTriggerComponent.h"
#include "TutorialPromptComponent.h"
#include "TutorialPromptManager.h"

namespace
{
    // Evaluates 32-bit bitmasks packed in PxFilterData to resolve collision pairs
    physx::PxFilterFlags CustomSimulationFilterShader(
        physx::PxFilterObjectAttributes attributes0,
        physx::PxFilterData filterData0,
        physx::PxFilterObjectAttributes attributes1,
        physx::PxFilterData filterData1,
        physx::PxPairFlags& pairFlags,
        const void* constantBlock,
        physx::PxU32 constantBlockSize) noexcept
    {
        // Suppress collisions if either object is unassigned or configured to None
        if (filterData0.word0 == CollisionLayer::None || filterData1.word0 == CollisionLayer::None)
        {
            return physx::PxFilterFlag::eSUPPRESS;
        }

        // Mutual collision test: Both objects must consent to collide with each other's layer
        const bool pairMatches{
            ((filterData0.word0 & filterData1.word1) != 0) &&
            ((filterData1.word0 & filterData0.word1) != 0)
        };

        if (!pairMatches)
        {
            return physx::PxFilterFlag::eSUPPRESS;
        }

        // Trigger Volume Detection
        const bool isTrigger0{ physx::PxFilterObjectIsTrigger(attributes0) };
        const bool isTrigger1{ physx::PxFilterObjectIsTrigger(attributes1) };

        if (isTrigger0 || isTrigger1)
        {
            pairFlags = physx::PxPairFlag::eTRIGGER_DEFAULT;
            return physx::PxFilterFlag::eDEFAULT;
        }

        // Standard Solid Rigidbody Collision Resolution
        pairFlags = physx::PxPairFlag::eCONTACT_DEFAULT
            | physx::PxPairFlag::eNOTIFY_TOUCH_FOUND
            | physx::PxPairFlag::eNOTIFY_TOUCH_LOST
            | physx::PxPairFlag::eNOTIFY_CONTACT_POINTS;

        return physx::PxFilterFlag::eDEFAULT;
    }

    // PhysX trigger event bridge
    class EngineSimulationEventCallback final : public physx::PxSimulationEventCallback
    {
    public:
        void onConstraintBreak(physx::PxConstraintInfo*, physx::PxU32) override {}
        void onWake(physx::PxActor**, physx::PxU32) override {}
        void onSleep(physx::PxActor**, physx::PxU32) override {}
        void onContact(const physx::PxContactPairHeader&, const physx::PxContactPair*, physx::PxU32) override {}
        void onAdvance(const physx::PxRigidBody* const*, const physx::PxTransform*, const physx::PxU32) override {}

        void onTrigger(physx::PxTriggerPair* pairs, physx::PxU32 count) override
        {
            for (physx::PxU32 i{ 0 }; i < count; ++i)
            {
                const physx::PxTriggerPair& pair{ pairs[i] };

                if (pair.flags & (physx::PxTriggerPairFlag::eREMOVED_SHAPE_TRIGGER | physx::PxTriggerPairFlag::eREMOVED_SHAPE_OTHER))
                {
                    continue;
                }
                if (!pair.triggerActor || !pair.otherActor)
                {
                    continue;
                }

                auto* triggerObj{ static_cast<GameObject*>(pair.triggerActor->userData) };
                auto* otherObj{ static_cast<GameObject*>(pair.otherActor->userData) };
                if (!triggerObj || !otherObj)
                {
                    continue;
                }

                if (pair.status == physx::PxPairFlag::eNOTIFY_TOUCH_FOUND)
                {
                    if (const auto* respawnTrigger{ triggerObj->GetComponent<RespawnTriggerComponent>() })
                    {
                        respawnTrigger->OnPlayerEntered(otherObj);
                    }
                    if (triggerObj->GetComponent<TutorialPromptComponent>() != nullptr)
                    {
                        TutorialPromptManager::Instance().NotifyPlayerEntered(triggerObj);
                    }
                }
                else if (pair.status == physx::PxPairFlag::eNOTIFY_TOUCH_LOST)
                {
                    if (triggerObj->GetComponent<TutorialPromptComponent>() != nullptr)
                    {
                        TutorialPromptManager::Instance().NotifyPlayerExited(triggerObj);
                    }
                }
            }
        }
    };

    EngineSimulationEventCallback s_simulationEventCallback{};
}

void PhysicsManager::Initialize()
{
    // Create PhysX Foundation
    m_foundation.reset(PxCreateFoundation(PX_PHYSICS_VERSION, m_allocator, m_errorCallback));
    assert(m_foundation && "PhysX Foundation initialization failed!");

    // Initialize main Physics SDK
    const physx::PxTolerancesScale scale{};
    m_physics.reset(PxCreatePhysics(PX_PHYSICS_VERSION, *m_foundation, scale, true, nullptr));
    assert(m_physics && "PhysX Physics SDK initialization failed!");

    // Configure scene descriptor with dual-thread CPU dispatcher and BVH midphase
    physx::PxSceneDesc sceneDesc{ m_physics->getTolerancesScale() };
    sceneDesc.gravity = physx::PxVec3{ 0.0f, -9.81f, 0.0f };

    m_dispatcher.reset(physx::PxDefaultCpuDispatcherCreate(2));
    sceneDesc.cpuDispatcher = m_dispatcher.get();

    // Bind our custom bitmask filter and trigger event callback
    sceneDesc.filterShader = CustomSimulationFilterShader;
    sceneDesc.simulationEventCallback = &s_simulationEventCallback;

    // Create Scene, Character Controller Manager, and Default Surface Material
    m_scene.reset(m_physics->createScene(sceneDesc));
    assert(m_scene && "PhysX Scene creation failed!");

    m_controllerManager.reset(PxCreateControllerManager(*m_scene));
    m_defaultMaterial.reset(m_physics->createMaterial(0.5f, 0.5f, 0.1f));
}

void PhysicsManager::Simulate(const float dt)
{
    if (!m_scene)
    {
        return;
    }

    // Accumulate elapsed frame delta time
    m_accumulator += dt;

    int stepCount{ 0 };
    while (m_accumulator >= PhysicsConfig::s_fixedTimestep && stepCount < PhysicsConfig::s_maxSubSteps)
    {
        // Execute fixed simulation step using pre-allocated scratch memory buffer
        m_scene->simulate(
            PhysicsConfig::s_fixedTimestep,
            nullptr,
            m_scratchBuffer.data(),
            static_cast<physx::PxU32>(m_scratchBuffer.size()),
            true
        );
        m_scene->fetchResults(true);

        m_accumulator -= PhysicsConfig::s_fixedTimestep;
        ++stepCount;
    }

    // Drop leftover time if spiral-of-death threshold is exceeded to avoid frame hitching
    if (stepCount >= PhysicsConfig::s_maxSubSteps)
    {
        m_accumulator = 0.0f;
    }
}

void PhysicsManager::Shutdown() noexcept
{
    // Release all cached triangle meshes before tearing down the Physics SDK
    for (auto& [modelPtr, meshList] : m_meshCache)
    {
        for (auto* mesh : meshList)
        {
            if (mesh)
            {
                mesh->release();
            }
        }
    }
    m_meshCache.clear();

    // Release scene actors and controllers via RAII smart pointers
    m_defaultMaterial.reset();
    m_controllerManager.reset();
    m_scene.reset();
    m_dispatcher.reset();
    m_physics.reset();
    m_foundation.reset();
}

[[nodiscard]] const std::vector<physx::PxTriangleMesh*>& PhysicsManager::GetOrCreateTriangleMeshes(const Model* model)
{
    // Return empty fallback list on invalid pointer
    static const std::vector<physx::PxTriangleMesh*> s_emptyMeshes{};
    if (!model)
    {
        return s_emptyMeshes;
    }

    // Return cached mesh vector if previously cooked
    if (const auto it{ m_meshCache.find(model) }; it != m_meshCache.end())
    {
        return it->second;
    }

    // Cook new mesh vector, emplace into cache map, and return reference
    auto cookedMeshes{ CookModelMeshes(model) };
    const auto [insertedIt, success] { m_meshCache.emplace(model, std::move(cookedMeshes)) };
    return insertedIt->second;
}

[[nodiscard]] std::vector<physx::PxTriangleMesh*> PhysicsManager::CookModelMeshes(const Model* model)
{
    std::vector<physx::PxTriangleMesh*> results{};
    if (!model || !m_physics)
    {
        return results;
    }

    // Configure production-grade cooking parameters with BVH34 midphase structures
    const physx::PxTolerancesScale tolerances{ m_physics->getTolerancesScale() };
    physx::PxCookingParams cookingParams{ tolerances };

    // Use fast midphase queries with 4 triangles per leaf
    cookingParams.midphaseDesc.setToDefault(physx::PxMeshMidPhase::eBVH34);
    cookingParams.midphaseDesc.mBVH34Desc.numPrimsPerLeaf = 4;
    cookingParams.suppressTriangleMeshRemapTable = true;

    for (const auto& subMesh : model->GetMeshes())
    {
        if (subMesh.vertices.empty() || subMesh.indices.empty())
        {
            continue;
        }

        // Bake bone / node transforms into local vertex array
        std::vector<physx::PxVec3> bakedVertices{};
        bakedVertices.reserve(subMesh.vertices.size());
        const DirectX::XMMATRIX globalMat{ DirectX::XMLoadFloat4x4(&subMesh.node->globalTransform) };

        for (const auto& vertex : subMesh.vertices)
        {
            const DirectX::XMVECTOR localPos{ DirectX::XMLoadFloat3(&vertex.position) };
            const DirectX::XMVECTOR transformedPos{ DirectX::XMVector3TransformCoord(localPos, globalMat) };

            DirectX::XMFLOAT3 bakedPos{};
            DirectX::XMStoreFloat3(&bakedPos, transformedPos);
            bakedVertices.emplace_back(bakedPos.x, bakedPos.y, bakedPos.z);
        }

        // Setup triangle mesh descriptor
        physx::PxTriangleMeshDesc meshDesc{};
        meshDesc.points.count = static_cast<physx::PxU32>(bakedVertices.size());
        meshDesc.points.stride = sizeof(physx::PxVec3);
        meshDesc.points.data = bakedVertices.data();
        meshDesc.triangles.count = static_cast<physx::PxU32>(subMesh.indices.size() / 3);
        meshDesc.triangles.stride = 3 * sizeof(std::uint32_t);
        meshDesc.triangles.data = subMesh.indices.data();

        // Cook the mesh directly into the runtime PhysX insertion callback
        if (physx::PxTriangleMesh * triMesh{ PxCreateTriangleMesh(cookingParams, meshDesc, m_physics->getPhysicsInsertionCallback()) })
        {
            results.push_back(triMesh);
        }
    }

    return results;
}