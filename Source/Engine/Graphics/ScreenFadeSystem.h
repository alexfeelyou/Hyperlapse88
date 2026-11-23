#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <functional>
#include <memory>
#include "Primitive.h"

struct ID3D11DeviceContext;
class Scene;

// Singleton system for managing full-screen fade transitions between scenes or to black.
class ScreenFadeSystem final
{
public:
    enum class Phase : std::uint8_t
    {
        idle = 0,
        fading_out,
        holding_black,
        fading_in
    };

    ScreenFadeSystem(const ScreenFadeSystem&) = delete;
    ScreenFadeSystem& operator=(const ScreenFadeSystem&) = delete;
    ScreenFadeSystem(ScreenFadeSystem&&) = delete;
    ScreenFadeSystem& operator=(ScreenFadeSystem&&) = delete;

    [[nodiscard]] static ScreenFadeSystem& Instance() noexcept;

    // Releases GPU resources before device teardown.
    void Shutdown() noexcept;

    // Advances active fade timers and executes queued callbacks at peak black.
    void Update(float dt) noexcept;

    // Draws a single full-screen quad on the currently bound LDR render target.
    void Render(ID3D11DeviceContext* dc, float screenW, float screenH) noexcept;

    // Immediately fades from solid color to transparent 
    void StartFadeIn(float duration, const DirectX::XMFLOAT4& color = { 0.0f, 0.0f, 0.0f, 1.0f }) noexcept;

    // Fades to solid color, swaps the active Scene, then automatically fades back in.
    void TransitionToScene(
        float fadeOutDuration,
        float fadeInDuration,
        const DirectX::XMFLOAT4& color,
        std::function<std::unique_ptr<Scene>()> sceneFactory
    ) noexcept;

    // Fades to solid color and invokes a one-shot action (e.g., Framework::Quit).
    void FadeOutAndExecute(
        float fadeOutDuration,
        const DirectX::XMFLOAT4& color,
        std::function<void()> onBlackCallback
    ) noexcept;

    // Immediately cancels any active fade and restores alpha to 0 (used on Editor Stop).
    void Cancel() noexcept;

    [[nodiscard]] bool IsActive() const noexcept { return m_phase != Phase::idle || m_alpha > 0.001f; }
    [[nodiscard]] bool IsBlockingInput() const noexcept { return m_phase == Phase::fading_out || m_phase == Phase::holding_black; }
    [[nodiscard]] float GetAlpha() const noexcept { return m_alpha; }

private:
    ScreenFadeSystem() = default;
    ~ScreenFadeSystem() = default;

    void EnsurePrimitive() noexcept;

    std::unique_ptr<Primitive> m_primitive{};
    Phase m_phase{ Phase::idle };

    DirectX::XMFLOAT4 m_color{ 0.0f, 0.0f, 0.0f, 1.0f };
    float m_alpha{ 0.0f };
    float m_fadeOutDuration{ 0.5f };
    float m_fadeInDuration{ 0.5f };
    bool  m_autoFadeInAfterCallback{ false };

    std::function<void()> m_onBlackCallback{};
};