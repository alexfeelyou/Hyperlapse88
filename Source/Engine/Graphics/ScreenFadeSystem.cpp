#include <algorithm>
#include "System/Graphics.h"
#include "Framework.h"
#include "Scene.h"
#include "ScreenFadeSystem.h"

ScreenFadeSystem& ScreenFadeSystem::Instance() noexcept
{
    static ScreenFadeSystem s_instance{};
    return s_instance;
}

void ScreenFadeSystem::Shutdown() noexcept
{
    m_onBlackCallback = nullptr;
    m_primitive.reset();
    m_phase = Phase::idle;
    m_alpha = 0.0f;
}

void ScreenFadeSystem::EnsurePrimitive() noexcept
{
    if (!m_primitive)
    {
        if (auto* const device{ Graphics::Instance().GetDevice() })
        {
            m_primitive = std::make_unique<Primitive>(device);
        }
    }
}

void ScreenFadeSystem::StartFadeIn(float duration, const DirectX::XMFLOAT4& color) noexcept
{
    m_color = color;
    m_fadeInDuration = (std::max)(0.0f, duration);
    m_onBlackCallback = nullptr;
    m_autoFadeInAfterCallback = false;

    if (m_fadeInDuration <= 0.0001f)
    {
        m_alpha = 0.0f;
        m_phase = Phase::idle;
        return;
    }

    m_alpha = 1.0f;
    m_phase = Phase::fading_in;
}

void ScreenFadeSystem::TransitionToScene(
    float fadeOutDuration,
    float fadeInDuration,
    const DirectX::XMFLOAT4& color,
    std::function<std::unique_ptr<Scene>()> sceneFactory) noexcept
{
    if (IsBlockingInput() || !sceneFactory)
    {
        return;
    }

    m_color = color;
    m_fadeOutDuration = (std::max)(0.0f, fadeOutDuration);
    m_fadeInDuration = (std::max)(0.0f, fadeInDuration);
    m_autoFadeInAfterCallback = true;

    m_onBlackCallback = [factory = std::move(sceneFactory)]() mutable
        {
            if (auto* const fw{ Framework::Instance() })
            {
                fw->ChangeScene(std::move(factory));
            }
        };

    if (m_fadeOutDuration <= 0.0001f)
    {
        m_alpha = 1.0f;
        m_phase = Phase::holding_black;
        return;
    }

    m_phase = Phase::fading_out;
}

void ScreenFadeSystem::FadeOutAndExecute(
    float fadeOutDuration,
    const DirectX::XMFLOAT4& color,
    std::function<void()> onBlackCallback) noexcept
{
    if (IsBlockingInput())
    {
        return;
    }

    m_color = color;
    m_fadeOutDuration = (std::max)(0.0f, fadeOutDuration);
    m_fadeInDuration = 0.0f;
    m_autoFadeInAfterCallback = false;
    m_onBlackCallback = std::move(onBlackCallback);

    if (m_fadeOutDuration <= 0.0001f)
    {
        m_alpha = 1.0f;
        m_phase = Phase::holding_black;
        return;
    }

    m_phase = Phase::fading_out;
}

void ScreenFadeSystem::Cancel() noexcept
{
    m_phase = Phase::idle;
    m_alpha = 0.0f;
    m_onBlackCallback = nullptr;
    m_autoFadeInAfterCallback = false;
}

void ScreenFadeSystem::Update(float dt) noexcept
{
    switch (m_phase)
    {
    case Phase::idle:
        return;

    case Phase::fading_out:
        m_alpha += (m_fadeOutDuration > 0.0001f) ? (dt / m_fadeOutDuration) : 1.0f;
        if (m_alpha >= 1.0f)
        {
            m_alpha = 1.0f;
            m_phase = Phase::holding_black;
        }
        break;

    case Phase::holding_black:
    {
        // Execute queued transition once while the screen covered
        if (m_onBlackCallback)
        {
            auto callback{ std::move(m_onBlackCallback) };
            m_onBlackCallback = nullptr;
            callback();
        }

        if (m_autoFadeInAfterCallback)
        {
            m_autoFadeInAfterCallback = false;
            m_phase = (m_fadeInDuration > 0.0001f) ? Phase::fading_in : Phase::idle;
            if (m_phase == Phase::idle)
            {
                m_alpha = 0.0f;
            }
        }
        break;
    }

    case Phase::fading_in:
        m_alpha -= (m_fadeInDuration > 0.0001f) ? (dt / m_fadeInDuration) : 1.0f;
        if (m_alpha <= 0.0f)
        {
            m_alpha = 0.0f;
            m_phase = Phase::idle;
        }
        break;
    }
}

void ScreenFadeSystem::Render(ID3D11DeviceContext* dc, float screenW, float screenH) noexcept
{
    if (!dc || m_alpha <= 0.001f)
    {
        return;
    }

    EnsurePrimitive();
    if (!m_primitive)
    {
        return;
    }

    auto* const rs{ Graphics::Instance().GetRenderState() };
    dc->OMSetBlendState(rs->GetBlendState(BlendState::Transparency), nullptr, 0xFFFFFFFF);
    dc->OMSetDepthStencilState(rs->GetDepthStencilState(DepthState::NoTestNoWrite), 0);

    m_primitive->Rect(
        0.0f, 0.0f, screenW, screenH,
        0.0f, 0.0f, 0.0f,
        m_color.x, m_color.y, m_color.z, m_alpha
    );
    m_primitive->Render(dc);
}