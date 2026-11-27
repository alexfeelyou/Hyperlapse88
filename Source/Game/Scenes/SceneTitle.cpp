#include <DirectXMath.h>
#include <filesystem>
#include "System/AudioManager.h"
#include "System/Graphics.h"
#include "System/PhysicsManager.h"
#include "CameraComponent.h"
#include "CameraController.h"
#include "EditorManager.h"
#include "EffectManager.h"
#include "Framework.h"
#include "SceneSerializer.h"
#include "SceneTitle.h"
#include "ScreenFadeSystem.h"
#include "TitleMenuComponent.h"
#include "UI2DBatcher.h"
#include "VirtualCameraComponent.h"

using namespace DirectX;

SceneTitle::SceneTitle()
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
    m_mainCamera->SetPosition({ 0.0f, 3.0f, -10.0f });
    camCtrl.SetActiveCamera(m_mainCamera);

    PhysicsManager::Instance().Initialize();

    // Load Title 3D objects, lights, cameras, and TitleMenuComponent from JSON
    SceneSerializer::Load(GetSceneSavePath(), m_sceneRoot.get());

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
        ResetTitleMenuComponents(m_sceneRoot.get(), true);
    }
}

SceneTitle::~SceneTitle()
{
    if (EditorManager::Instance().GetEditorMode() == EditorMode::Edit)
    {
        EditorManager::Instance().SaveUserPreferences(this, m_mainCamera.get());
    }

    AudioManager::Instance().StopMusic();
    EffectManager::Instance().StopAll();
    m_sceneRoot.reset();
    PhysicsManager::Instance().Shutdown();

    std::error_code ec{};
    std::filesystem::remove("Data/Scenes/AutoSave_TitlePlayMode.json", ec);
}

void SceneTitle::ResetTitleMenuComponents(GameObject* node, bool triggerFadeIn) noexcept
{
    if (!node) return;

    if (auto* const titleMenu{ node->GetComponent<TitleMenuComponent>() })
    {
        titleMenu->ResetSequence(triggerFadeIn);
    }

    for (const auto& child : node->GetChildren())
    {
        ResetTitleMenuComponents(child.get(), triggerFadeIn);
    }
}

void SceneTitle::Update(float elapsedTime)
{
    const EditorMode currentMode{ EditorManager::Instance().GetEditorMode() };

    if (m_lastEditorMode != currentMode)
    {
        if (currentMode == EditorMode::Play && m_lastEditorMode == EditorMode::Edit)
        {
            EditorManager::Instance().SaveUserPreferences(this, CameraController::Instance().GetActiveCamera().get());
            SceneSerializer::Save("Data/Scenes/AutoSave_TitlePlayMode.json", m_sceneRoot.get(), false);
            CameraController::Instance().SetEnabled(false);
            ResetTitleMenuComponents(m_sceneRoot.get(), true);
        }
        else if (currentMode == EditorMode::Edit)
        {
            EditorManager::Instance().ClearSelection();
            ScreenFadeSystem::Instance().Cancel();

            if (m_sceneRoot)
            {
                m_sceneRoot->ClearChildren();
            }
            SceneSerializer::Load("Data/Scenes/AutoSave_TitlePlayMode.json", m_sceneRoot.get(), false);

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

void SceneTitle::Render(float dt, Camera* camera)
{
    Camera* targetCam{ camera ? camera : m_mainCamera.get() };

    // In Play Mode, use the scene's authored CameraComponent if present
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

    static std::uint32_t s_taaFrameIndex{ 0 };
    if (targetCam && m_postProcess)
    {
        targetCam->SetJitterEnabled(m_postProcess->IsEnabled() && m_postProcess->GetTemporalAA().IsEnabled());
        targetCam->AdvanceJitter(++s_taaFrameIndex, screenW, screenH);
    }

    // 3D HDR World Pass
    if (m_postProcess && m_postProcess->IsEnabled())
    {
        m_postProcess->BeginCapture();
    }
    else
    {
        ID3D11RenderTargetView* originalRTV{ nullptr };
        ID3D11DepthStencilView* originalDSV{ nullptr };
        dc->OMGetRenderTargets(1, &originalRTV, &originalDSV);
        if (originalRTV)
        {
            constexpr float clearColor[4]{ 0.0f, 0.0f, 0.0f, 1.0f };
            dc->ClearRenderTargetView(originalRTV, clearColor);
            originalRTV->Release();
        }
        if (originalDSV)
        {
            dc->ClearDepthStencilView(originalDSV, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
            originalDSV->Release();
        }
    }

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

    // Post-Process Resolve (HDR Linear -> LDR sRGB)
    if (m_postProcess && m_postProcess->IsEnabled())
    {
        m_postProcess->EndCapture(dt);
    }

    // Post-Tonemap LDR 2D UI & Screen Fade (Zero Bloom / Zero Double-Gamma)
    if (m_sceneRoot)
    {
        m_sceneRoot->RenderUI(dc, screenW, screenH);
    }
    Engine::Graphics::UI2DBatcher::Instance().Flush(dc, screenW, screenH);
    ScreenFadeSystem::Instance().Render(dc, screenW, screenH);

    if (targetCam)
    {
        targetCam->CachePreviousViewProjection();
    }
}

void SceneTitle::RenderWorld(Camera* camera)
{
    if (!camera) return;

    auto* const dc{ Graphics::Instance().GetDeviceContext() };
    if (Graphics::Instance().GetLightManager().HasSkybox())
    {
        Graphics::Instance().GetSkyboxRenderer()->Render(dc, *camera, Graphics::Instance().GetLightManager().GetSkyboxSRV());
    }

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

void SceneTitle::OnResize(int width, int height)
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