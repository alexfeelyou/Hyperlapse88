#include <DirectXMath.h>
#include <filesystem>
#include <utility>
#include "System/AssetManager.h"
#include "System/AudioManager.h"
#include "System/Graphics.h"
#include "System/PhysicsManager.h"
#include "CameraComponent.h"
#include "CameraController.h"
#include "EditorManager.h"
#include "EffectManager.h"
#include "Framework.h"
#include "LoadingScreenComponent.h"
#include "SceneLoading.h"
#include "SceneSerializer.h"
#include "ScreenFadeSystem.h"
#include "UI2DBatcher.h"
#include "UIImageComponent.h"
#include "VirtualCameraComponent.h"

using namespace DirectX;

namespace
{
    // Dispatches UI components in two LDR passes so background sprites (sortOrder < 0)
    // render behind the 3D character without HDR tonemap/bloom distortion, while foreground HUD
    // (sortOrder >= 0) renders cleanly over both.
    void RenderSceneUIPass(
        GameObject* node,
        ID3D11DeviceContext* dc,
        float screenW,
        float screenH,
        bool backgroundPass)
    {
        if (!node || !node->IsActive()) return;

        for (const auto& comp : node->GetComponents())
        {
            if (!comp) continue;

            if (auto* const img{ dynamic_cast<UIImageComponent*>(comp.get()) })
            {
                const bool isBackgroundLayer{ img->GetSortOrder() < 0 };
                if (isBackgroundLayer == backgroundPass)
                {
                    img->RenderUI(dc, screenW, screenH);
                }
            }
            else if (!backgroundPass)
            {
                comp->RenderUI(dc, screenW, screenH);
            }
        }

        for (const auto& child : node->GetChildren())
        {
            RenderSceneUIPass(child.get(), dc, screenW, screenH, backgroundPass);
        }
    }

    [[nodiscard]] LoadingScreenComponent* FindLoadingScreenComponentRecursive(GameObject* node) noexcept
    {
        if (!node) return nullptr;

        if (auto* const comp{ node->GetComponent<LoadingScreenComponent>() })
        {
            return comp;
        }

        for (const auto& child : node->GetChildren())
        {
            if (auto* const found{ FindLoadingScreenComponentRecursive(child.get()) })
            {
                return found;
            }
        }
        return nullptr;
    }

    bool s_hasPendingTransition{ false };
    SceneLoading::TransitionRequest s_pendingTransition{};
}

void SceneLoading::SetNextTransition(TransitionRequest request) noexcept
{
    s_pendingTransition = std::move(request);
    s_hasPendingTransition = true;
}

void SceneLoading::ClearPendingTransition() noexcept
{
    s_hasPendingTransition = false;
    s_pendingTransition = TransitionRequest{};
}

bool SceneLoading::ConsumeNextTransition(TransitionRequest& outRequest) noexcept
{
    if (!s_hasPendingTransition)
    {
        return false;
    }

    outRequest = std::move(s_pendingTransition);
    s_hasPendingTransition = false;
    s_pendingTransition = TransitionRequest{};
    return true;
}

SceneLoading::SceneLoading()
{
    float screenW{ Config::DEFAULT_SCREEN_W };
    float screenH{ Config::DEFAULT_SCREEN_H };
    if (const auto* const window{ Framework::Instance()->GetMainWindow() })
    {
        screenW = static_cast<float>(window->GetWidth());
        screenH = static_cast<float>(window->GetHeight());
    }

    auto& camCtrl{ CameraController::Instance() };
    camCtrl.ClearCamera();

    m_mainCamera = std::make_shared<Camera>();
    m_mainCamera->SetPerspectiveFov(XMConvertToRadians(Config::CAM_FOV), screenW / screenH, Config::CAM_NEAR, Config::CAM_FAR);
    m_mainCamera->SetPosition({ 0.0f, 1.2f, -4.5f });
    camCtrl.SetActiveCamera(m_mainCamera);

    PhysicsManager::Instance().Initialize();

    std::error_code ec{};
    if (std::filesystem::is_regular_file(GetSceneSavePath(), ec))
    {
        SceneSerializer::Load(GetSceneSavePath(), m_sceneRoot.get());
    }
    else
    {
        CreateDefaultSceneObjects();
    }

    m_postProcess = std::make_unique<PostProcessManager>();
    m_postProcess->Initialize(static_cast<int>(screenW), static_cast<int>(screenH));
    m_postProcess->SetEnabled(true);
    m_postProcess->LoadConfig(GetPostProcessProfilePath());

    m_lastEditorMode = EditorManager::Instance().GetEditorMode();
    if (m_lastEditorMode == EditorMode::Edit)
    {
        EditorManager::Instance().LoadUserPreferences(this, m_mainCamera.get());
        camCtrl.SyncFromActiveCamera();
        camCtrl.SetEnabled(true);

        if (m_sceneRoot)
        {
            m_sceneRoot->Update(0.0f);
            m_sceneRoot->LateUpdate(0.0f);
        }
    }
    else
    {
        camCtrl.SetEnabled(false);

        TransitionRequest pendingRequest{};
        const bool hasOverride{ ConsumeNextTransition(pendingRequest) };

        // Previous scene is already destroyed by Framework::Update; evict unreferenced VRAM/RAM assets
        // while keeping shared assets (e.g., turntable character mesh) resident.
        if (!hasOverride || pendingRequest.unloadUnusedBeforePrewarm)
        {
            Engine::System::AssetManager::Instance().UnloadUnusedAssets();
        }

        if (hasOverride)
        {
            if (auto* const loadingComp{ FindLoadingScreenComponentRecursive(m_sceneRoot.get()) })
            {
                const auto mappedTarget{
                    (pendingRequest.target == TargetScene::title)
                        ? LoadingScreenComponent::TargetScene::title
                        : LoadingScreenComponent::TargetScene::game
                };
                loadingComp->ApplyTransitionOverride(
                    mappedTarget,
                    pendingRequest.sceneJsonPath,
                    pendingRequest.minDisplayDurationOverride
                );
            }
        }
    }
}

SceneLoading::~SceneLoading()
{
    ClearPendingTransition();

    if (EditorManager::Instance().GetEditorMode() == EditorMode::Edit)
    {
        EditorManager::Instance().SaveUserPreferences(this, m_mainCamera.get());
    }

    AudioManager::Instance().StopMusic();
    EffectManager::Instance().StopAll();
    m_sceneRoot.reset();
    PhysicsManager::Instance().Shutdown();

    std::error_code ec{};
    std::filesystem::remove("Data/Scenes/AutoSave_LoadingPlayMode.json", ec);
}

void SceneLoading::CreateDefaultSceneObjects()
{
    if (!m_sceneRoot) return;

    // Background 2D Sprite node (sortOrder < 0 flushes behind the 3D character pass)
    auto bgObj{ std::make_unique<GameObject>("Loading_Background") };
    auto* const bgImg{ bgObj->AddComponent<UIImageComponent>() };
    bgImg->setAnchorPreset(UIImageComponent::AnchorPreset::stretch_full);
    bgImg->setSortOrder(-100);
    m_sceneRoot->AddChild(std::move(bgObj));

    // 2. Loading HUD & 3D Turntable Controller
    auto uiObj{ std::make_unique<GameObject>("Loading_UI") };
    uiObj->AddComponent<LoadingScreenComponent>();
    m_sceneRoot->AddChild(std::move(uiObj));
}

void SceneLoading::Update(float elapsedTime)
{
    const EditorMode currentMode{ EditorManager::Instance().GetEditorMode() };

    if (m_lastEditorMode != currentMode)
    {
        if (currentMode == EditorMode::Play && m_lastEditorMode == EditorMode::Edit)
        {
            EditorManager::Instance().SaveUserPreferences(this, CameraController::Instance().GetActiveCamera().get());
            SceneSerializer::Save("Data/Scenes/AutoSave_LoadingPlayMode.json", m_sceneRoot.get(), false);
            CameraController::Instance().SetEnabled(false);
        }
        else if (currentMode == EditorMode::Edit)
        {
            EditorManager::Instance().ClearSelection();
            ScreenFadeSystem::Instance().Cancel();
            ClearPendingTransition();
            if (m_sceneRoot)
            {
                m_sceneRoot->ClearChildren();
            }
            SceneSerializer::Load("Data/Scenes/AutoSave_LoadingPlayMode.json", m_sceneRoot.get(), false);
            EditorManager::Instance().LoadUserPreferences(this, CameraController::Instance().GetActiveCamera().get());
            CameraController::Instance().SyncFromActiveCamera();
            CameraController::Instance().SetEnabled(true);

            Scene::Update(0.0f);
            Scene::LateUpdate(0.0f);
            EffectManager::Instance().StopAll();
            AudioManager::Instance().StopMusic();
        }
        else if (currentMode == EditorMode::Pause)
        {
            CameraController::Instance().SetEnabled(true);
        }
        else if (currentMode == EditorMode::Play && m_lastEditorMode == EditorMode::Pause)
        {
            CameraController::Instance().SetEnabled(false);
        }

        m_lastEditorMode = currentMode;
    }

    const bool isPlaying{ currentMode == EditorMode::Play };
    CameraController::Instance().Update(elapsedTime);

    const float sceneDt{ isPlaying ? elapsedTime : 0.0f };
    Scene::Update(sceneDt);
    Scene::LateUpdate(sceneDt);
    EffectManager::Instance().Update(sceneDt);
}

void SceneLoading::Render(float dt, Camera* camera)
{
    Camera* targetCam{ camera ? camera : m_mainCamera.get() };

    if (EditorManager::Instance().GetEditorMode() == EditorMode::Play && m_sceneRoot)
    {
        for (const auto& child : m_sceneRoot->GetChildren())
        {
            if (auto* const brain{ child->GetComponent<CameraComponent>() })
            {
                targetCam = brain->GetCamera().get();
                break;
            }
        }
    }

    auto* const dc{ Graphics::Instance().GetDeviceContext() };
    auto* const rs{ Graphics::Instance().GetRenderState() };

    float screenW{ Config::DEFAULT_SCREEN_W };
    float screenH{ Config::DEFAULT_SCREEN_H };
    if (const auto* const window{ Framework::Instance()->GetMainWindow() })
    {
        screenW = static_cast<float>(window->GetWidth());
        screenH = static_cast<float>(window->GetHeight());
    }

    // Capture the active LDR sRGB render target & depth buffer before any post-process pass runs
    ID3D11RenderTargetView* ldrRTV{ nullptr };
    ID3D11DepthStencilView* ldrDSV{ nullptr };
    dc->OMGetRenderTargets(1, &ldrRTV, &ldrDSV);

    if (ldrRTV)
    {
        constexpr float clearColor[4]{ 0.85f, 0.85f, 0.85f, 1.0f };
        dc->ClearRenderTargetView(ldrRTV, clearColor);
    }
    if (ldrDSV)
    {
        dc->ClearDepthStencilView(ldrDSV, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    }

    // Restore LDR RTV + DSV directly so all 2D sprites, flat 3D character, and HUD render
    dc->OMSetRenderTargets(1, &ldrRTV, ldrDSV);

    // Background 2D Sprites (sortOrder < 0, e.g. Loading_Background at -100)
    if (m_sceneRoot)
    {
        RenderSceneUIPass(m_sceneRoot.get(), dc, screenW, screenH, true);
    }
    Engine::Graphics::UI2DBatcher::Instance().FlushUpTo(dc, screenW, screenH, -1);

    // Re-bind LDR RTV + DSV after UI2DBatcher and clear depth only so 3D geometry draws over the 2D background
    dc->OMSetRenderTargets(1, &ldrRTV, ldrDSV);
    if (ldrDSV)
    {
        dc->ClearDepthStencilView(ldrDSV, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    }

    // 3D Flat-Shaded Character Turntable
    dc->OMSetBlendState(rs->GetBlendState(BlendState::Opaque), nullptr, 0xFFFFFFFF);
    dc->OMSetDepthStencilState(rs->GetDepthStencilState(DepthState::TestAndWrite), 0);
    dc->RSSetState(rs->GetRasterizerState(RasterizerState::SolidCullBack));

    RenderWorld(targetCam);

    // Editor Gizmo Pass
    if (EditorManager::Instance().GetShowGizmos() && targetCam)
    {
        auto* const shapeRenderer{ Graphics::Instance().GetShapeRenderer() };
        auto* const primRenderer{ Graphics::Instance().GetPrimitiveRenderer() };
        GizmoContext ctx{ shapeRenderer, primRenderer, targetCam, EditorManager::Instance().GetGizmoMask() };

        if (m_sceneRoot) m_sceneRoot->DrawGizmo(ctx);
        VirtualCameraComponent::FlushGizmos(dc, targetCam);
        shapeRenderer->Render(dc, targetCam->GetView(), targetCam->GetProjection());
        primRenderer->Render(dc, targetCam->GetView(), targetCam->GetProjection(), D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    }
    else if (targetCam)
    {
        VirtualCameraComponent::FlushGizmos(dc, targetCam);
    }

    // Foreground 2D UI (sortOrder >= 0: Loading Bar, Number, Loading text) & Screen Fade
    if (m_sceneRoot)
    {
        RenderSceneUIPass(m_sceneRoot.get(), dc, screenW, screenH, false);
    }
    Engine::Graphics::UI2DBatcher::Instance().Flush(dc, screenW, screenH);
    ScreenFadeSystem::Instance().Render(dc, screenW, screenH);

    if (ldrRTV) ldrRTV->Release();
    if (ldrDSV) ldrDSV->Release();

    if (targetCam)
    {
        targetCam->CachePreviousViewProjection();
    }
}

void SceneLoading::RenderWorld(Camera* camera)
{
    if (!camera) return;

    auto* const dc{ Graphics::Instance().GetDeviceContext() };
    auto* const modelRenderer{ Graphics::Instance().GetModelRenderer() };
    RenderContext rc{ dc, Graphics::Instance().GetRenderState(), camera, &Graphics::Instance().GetLightManager() };

    if (m_postProcess)
    {
        rc.velocityRenderTargetView = (m_postProcess->IsEnabled() && m_postProcess->GetTemporalAA().IsEnabled())
            ? m_postProcess->GetVelocityRTV()
            : nullptr;
        rc.psxEnabled = (m_postProcess->IsEnabled() && m_postProcess->GetPSX().GetData().enabled);
        rc.psxResWidth = m_postProcess->GetPSX().GetData().resWidth;
        rc.psxResHeight = m_postProcess->GetPSX().GetData().resHeight;
    }

    if (m_sceneRoot) m_sceneRoot->Render(modelRenderer);
    modelRenderer->Render(rc);
    EffectManager::Instance().Render(camera);
}

void SceneLoading::OnResize(int width, int height)
{
    if (height <= 0) height = 1;
    if (m_mainCamera)
    {
        m_mainCamera->SetAspectRatio(static_cast<float>(width) / static_cast<float>(height));
    }
    if (m_postProcess)
    {
        m_postProcess->OnResize(width, height);
    }
}