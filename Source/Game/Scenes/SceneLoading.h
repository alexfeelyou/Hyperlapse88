#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include "Camera.h"
#include "PostProcessManager.h"
#include "Scene.h"

enum class EditorMode : std::uint8_t;

// Renders a 2D background 
// and post-tonemap 2D progress UI before transitioning into SceneGame.
class SceneLoading final : public Scene
{
public:
    SceneLoading();
    ~SceneLoading() override;

    SceneLoading(const SceneLoading&) = delete;
    SceneLoading& operator=(const SceneLoading&) = delete;
    SceneLoading(SceneLoading&&) = delete;
    SceneLoading& operator=(SceneLoading&&) = delete;

    void Update(float elapsedTime) override;
    void Render(float dt, Camera* camera = nullptr) override;
    void OnResize(int width, int height) override;

    [[nodiscard]] Camera* GetMainCamera() const noexcept override { return m_mainCamera.get(); }
    [[nodiscard]] PostProcessManager* GetPostProcessManager() const noexcept override { return m_postProcess.get(); }

    [[nodiscard]] std::string_view GetSceneSavePath() const noexcept override { return "Data/Scenes/Scene_Loading.json"; }
    [[nodiscard]] std::string_view GetPostProcessProfilePath() const noexcept override { return "Data/Config/PostProcess_Loading.json"; }
    [[nodiscard]] std::string_view GetSceneName() const noexcept override { return "Scene_Loading"; }

private:
    struct Config
    {
        static constexpr float DEFAULT_SCREEN_W{ 1920.0f };
        static constexpr float DEFAULT_SCREEN_H{ 1080.0f };
        static constexpr float CAM_FOV{ 45.0f };
        static constexpr float CAM_NEAR{ 0.1f };
        static constexpr float CAM_FAR{ 1000.0f };
    };

    void CreateDefaultSceneObjects();
    void RenderWorld(Camera* camera);

    std::shared_ptr<Camera> m_mainCamera{};
    std::unique_ptr<PostProcessManager> m_postProcess{};
    EditorMode m_lastEditorMode{};
};