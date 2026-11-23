#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include "Camera.h"
#include "PostProcessManager.h"
#include "Scene.h"

enum class EditorMode : std::uint8_t;

class SceneTitle final : public Scene
{
public:
    SceneTitle();
    ~SceneTitle() override;

    SceneTitle(const SceneTitle&) = delete;
    SceneTitle& operator=(const SceneTitle&) = delete;
    SceneTitle(SceneTitle&&) = delete;
    SceneTitle& operator=(SceneTitle&&) = delete;

    void Update(float elapsedTime) override;
    void Render(float dt, Camera* camera = nullptr) override;
    void OnResize(int width, int height) override;

    [[nodiscard]] Camera* GetMainCamera() const noexcept override { return m_mainCamera.get(); }
    [[nodiscard]] PostProcessManager* GetPostProcessManager() const noexcept override { return m_postProcess.get(); }

    [[nodiscard]] std::string_view GetSceneSavePath() const noexcept override { return "Data/Scenes/Scene_Title.json"; }
    [[nodiscard]] std::string_view GetPostProcessProfilePath() const noexcept override { return "Data/Config/PostProcess_Title.json"; }
    [[nodiscard]] std::string_view GetSceneName() const noexcept override { return "Scene_Title"; }

private:
    struct Config
    {
        static constexpr float DEFAULT_SCREEN_W{ 1920.0f };
        static constexpr float DEFAULT_SCREEN_H{ 1080.0f };
        static constexpr float CAM_FOV{ 45.0f };
        static constexpr float CAM_NEAR{ 0.1f };
        static constexpr float CAM_FAR{ 1000.0f };
    };

    void RenderWorld(Camera* camera);
    void ResetTitleMenuComponents(GameObject* node, bool triggerFadeIn) noexcept;

    std::shared_ptr<Camera> m_mainCamera{};
    std::unique_ptr<PostProcessManager> m_postProcess{};
    EditorMode m_lastEditorMode{};
};