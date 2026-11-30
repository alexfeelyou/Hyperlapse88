#include <algorithm>
#include <cmath>
#include <cstring>
#include "System/GpuResourceUtils.h"
#include "System/Graphics.h"
#include "System/Logger.h"
#include "UI2DBatcher.h"

namespace Engine::Graphics
{
    UI2DBatcher& UI2DBatcher::Instance() noexcept
    {
        static UI2DBatcher s_instance{};
        return s_instance;
    }

    void UI2DBatcher::EnsureInitialized(ID3D11Device* device) noexcept
    {
        if (m_isInitialized || !device)
        {
            return;
        }

        // Pre-reserve scratch buffers once
        m_commands.reserve(kMaxQuads);
        m_vertices.reserve(kMaxVertices);
        m_batches.reserve(128);

        // Allocate one shared dynamic vertex buffer for all 2D UI quads.
        D3D11_BUFFER_DESC vbDesc{};
        vbDesc.ByteWidth = static_cast<UINT>(sizeof(Vertex) * kMaxVertices);
        vbDesc.Usage = D3D11_USAGE_DYNAMIC;
        vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        if (FAILED(device->CreateBuffer(&vbDesc, nullptr, m_vertexBuffer.GetAddressOf())))
        {
            Log::Error("UI2DBatcher: Failed to create dynamic vertex buffer.");
            return;
        }

        // Reuse existing SpriteVS.cso / SpritePS.cso shaders so no duplicate shader assets are needed.
        const D3D11_INPUT_ELEMENT_DESC inputLayoutDesc[]
        {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };

        GpuResourceUtils::LoadVertexShader(
            device,
            "Data/Shader/SpriteVS.cso",
            inputLayoutDesc,
            static_cast<UINT>(std::size(inputLayoutDesc)),
            m_inputLayout.GetAddressOf(),
            m_vertexShader.GetAddressOf()
        );

        GpuResourceUtils::LoadPixelShader(
            device,
            "Data/Shader/SpritePS.cso",
            m_pixelShader.GetAddressOf()
        );

        // Explicit linear clamp sampler overrides any leftover point sampler from PostProcessManager::EndCapture.
        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        device->CreateSamplerState(&samplerDesc, m_linearSampler.GetAddressOf());

        m_isInitialized = true;
    }

    void UI2DBatcher::Submit(const UIDrawCommand& cmd) noexcept
    {
        // Reject invisible or unbound quads early before touching the command buffer.
        if (!cmd.srv || cmd.color.w <= 0.0001f || cmd.sizePx.x <= 0.0f || cmd.sizePx.y <= 0.0f)
        {
            return;
        }

        if (m_commands.size() >= kMaxQuads)
        {
            return;
        }

        UIDrawCommand queued{ cmd };
        queued.submitSequence = m_nextSequence++;
        m_commands.push_back(queued);
    }

    void UI2DBatcher::Flush(ID3D11DeviceContext* dc, float screenW, float screenH) noexcept
    {
        FlushUpTo(dc, screenW, screenH, INT32_MAX);
    }

    void UI2DBatcher::FlushUpTo(ID3D11DeviceContext* dc, float screenW, float screenH, std::int32_t maxSortOrder) noexcept
    {
        if (!dc || m_commands.empty() || screenW <= 0.0f || screenH <= 0.0f)
        {
            if (!dc || screenW <= 0.0f || screenH <= 0.0f)
            {
                m_commands.clear();
                m_nextSequence = 0;
            }
            return;
        }

        EnsureInitialized(::Graphics::Instance().GetDevice());
        if (!m_isInitialized)
        {
            m_commands.clear();
            m_nextSequence = 0;
            return;
        }

        // Sort by sortOrder first (background < logo < HUD),
        // then by SRV pointer to maximize same-texture batching, then by submission sequence.
        std::sort(m_commands.begin(), m_commands.end(),
            [](const UIDrawCommand& a, const UIDrawCommand& b) noexcept
            {
                if (a.sortOrder != b.sortOrder) return a.sortOrder < b.sortOrder;
                if (a.srv != b.srv) return a.srv < b.srv;
                return a.submitSequence < b.submitSequence;
            });

        // Flush only commands up to maxSortOrder so foreground overlays remain queued.
        const auto flushEnd{
            std::upper_bound(m_commands.begin(), m_commands.end(), maxSortOrder,
                [](std::int32_t limit, const UIDrawCommand& cmd) noexcept
                {
                    return limit < cmd.sortOrder;
                })
        };

        if (flushEnd == m_commands.begin())
        {
            return;
        }

        m_vertices.clear();
        m_batches.clear();

        const float invScreenW{ 2.0f / screenW };
        const float invScreenH{ 2.0f / screenH };

        for (auto it{ m_commands.begin() }; it != flushEnd; ++it)
        {
            const auto& cmd{ *it };
            const float px{ cmd.positionPx.x };
            const float py{ cmd.positionPx.y };
            const float left{ -cmd.pivot.x * cmd.sizePx.x };
            const float right{ (1.0f - cmd.pivot.x) * cmd.sizePx.x };
            const float top{ -cmd.pivot.y * cmd.sizePx.y };
            const float bottom{ (1.0f - cmd.pivot.y) * cmd.sizePx.y };

            DirectX::XMFLOAT2 corners[4]
            {
                { left,  top    }, // 0: Top-Left
                { right, top    }, // 1: Top-Right
                { left,  bottom }, // 2: Bottom-Left
                { right, bottom }, // 3: Bottom-Right
            };

            // Axis-aligned UI quads 
            if (std::abs(cmd.rotationDeg) > 0.0001f)
            {
                const float rad{ DirectX::XMConvertToRadians(cmd.rotationDeg) };
                const float c{ std::cos(rad) };
                const float s{ std::sin(rad) };
                for (auto& corner : corners)
                {
                    const float rx{ corner.x * c - corner.y * s };
                    const float ry{ corner.x * s + corner.y * c };
                    corner.x = rx;
                    corner.y = ry;
                }
            }

            Vertex v[4]{};
            const DirectX::XMFLOAT2 uvs[4]
            {
                { cmd.uvRect.x, cmd.uvRect.y },
                { cmd.uvRect.z, cmd.uvRect.y },
                { cmd.uvRect.x, cmd.uvRect.w },
                { cmd.uvRect.z, cmd.uvRect.w },
            };

            for (std::size_t i{ 0 }; i < 4; ++i)
            {
                const float sx{ corners[i].x + px };
                const float sy{ corners[i].y + py };
                v[i].position = { sx * invScreenW - 1.0f, 1.0f - sy * invScreenH, 0.0f };
                v[i].color = cmd.color;
                v[i].texcoord = uvs[i];
            }

            // Coalesce consecutive quads sharing the same SRV into a single draw call.
            if (m_batches.empty() || m_batches.back().srv != cmd.srv)
            {
                m_batches.push_back(DrawBatch{
                    cmd.srv,
                    static_cast<UINT>(m_vertices.size()),
                    0u
                    });
            }

            // Two triangles matching Sprite.cpp winding: (0,1,2) and (1,3,2)
            m_vertices.push_back(v[0]);
            m_vertices.push_back(v[1]);
            m_vertices.push_back(v[2]);
            m_vertices.push_back(v[1]);
            m_vertices.push_back(v[3]);
            m_vertices.push_back(v[2]);

            m_batches.back().vertexCount += static_cast<UINT>(kVerticesPerQuad);
        }

        // Single dynamic VB upload for all 2D UI quads in the frame.
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(dc->Map(m_vertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            std::memcpy(mapped.pData, m_vertices.data(), sizeof(Vertex) * m_vertices.size());
            dc->Unmap(m_vertexBuffer.Get(), 0);
        }

        // Bind shared 2D pipeline state ONCE for all batches.
        auto* const rs{ ::Graphics::Instance().GetRenderState() };
        dc->OMSetBlendState(rs->GetBlendState(BlendState::Transparency), nullptr, 0xFFFFFFFF);
        dc->OMSetDepthStencilState(rs->GetDepthStencilState(DepthState::NoTestNoWrite), 0);
        dc->RSSetState(rs->GetRasterizerState(RasterizerState::SolidCullNone));

        constexpr UINT stride{ sizeof(Vertex) };
        constexpr UINT offset{ 0 };
        dc->IASetVertexBuffers(0, 1, m_vertexBuffer.GetAddressOf(), &stride, &offset);
        dc->IASetInputLayout(m_inputLayout.Get());
        dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        dc->VSSetShader(m_vertexShader.Get(), nullptr, 0);
        dc->PSSetShader(m_pixelShader.Get(), nullptr, 0);
        dc->PSSetSamplers(0, 1, m_linearSampler.GetAddressOf());

        // Issue one draw call per unique texture run.
        for (const auto& batch : m_batches)
        {
            dc->PSSetShaderResources(0, 1, &batch.srv);
            dc->Draw(batch.vertexCount, batch.startVertex);
        }

        // Unbind SRV slot 0 to avoid hazards on subsequent frames.
        ID3D11ShaderResourceView* const nullSRV{ nullptr };
        dc->PSSetShaderResources(0, 1, &nullSRV);

        m_commands.erase(m_commands.begin(), flushEnd);
        if (m_commands.empty())
        {
            m_nextSequence = 0;
        }
    }

    void UI2DBatcher::Shutdown() noexcept
    {
        m_commands.clear();
        m_vertices.clear();
        m_batches.clear();
        m_linearSampler.Reset();
        m_vertexBuffer.Reset();
        m_inputLayout.Reset();
        m_pixelShader.Reset();
        m_vertexShader.Reset();
        m_isInitialized = false;
    }
}