#pragma once

#include <cstddef>
#include <cstdint>
#include <d3d11.h>
#include <DirectXMath.h>
#include <vector>
#include <wrl/client.h>

namespace Engine::Graphics
{
    // Flat POD draw command submitted by UI components during RenderUI().
    struct UIDrawCommand
    {
        ID3D11ShaderResourceView* srv{ nullptr };           // Non-owning; lifetime by AssetManager/component during frame
        DirectX::XMFLOAT2         positionPx{ 0.0f, 0.0f }; // Top-left or pivot-anchored screen position in pixels
        DirectX::XMFLOAT2         sizePx{ 100.0f, 100.0f }; // Quad dimensions in pixels
        DirectX::XMFLOAT2         pivot{ 0.5f, 0.5f };      // Normalized rotation/position pivot [0..1]
        DirectX::XMFLOAT4         uvRect{ 0.0f, 0.0f, 1.0f, 1.0f }; // (u0, v0, u1, v1)
        DirectX::XMFLOAT4         color{ 1.0f, 1.0f, 1.0f, 1.0f };  // Straight-alpha RGBA tint
        float                     rotationDeg{ 0.0f };      // Clockwise rotation in degrees
        std::int32_t              sortOrder{ 0 };           // Ascending draw order (0 = back, higher = front)
        std::uint32_t             submitSequence{ 0 };      // Tie-breaker for deterministic layering
    };

    // Centralized, single-buffer 2D UI sprite batcher.
    // Eliminates per-sprite VB/shader/state duplication and collapses same-texture quads into minimal draw calls.
    class UI2DBatcher final
    {
    public:
        static inline constexpr std::size_t kMaxQuads{ 2048 };
        static inline constexpr std::size_t kVerticesPerQuad{ 6 };
        static inline constexpr std::size_t kMaxVertices{ kMaxQuads * kVerticesPerQuad };

        UI2DBatcher(const UI2DBatcher&) = delete;
        UI2DBatcher& operator=(const UI2DBatcher&) = delete;
        UI2DBatcher(UI2DBatcher&&) = delete;
        UI2DBatcher& operator=(UI2DBatcher&&) = delete;

        // Returns the process-wide batcher instance.
        [[nodiscard]] static UI2DBatcher& Instance() noexcept;

        // Queues a 2D sprite quad for deferred, sorted submission on the LDR backbuffer.
        void Submit(const UIDrawCommand& cmd) noexcept;

        // Flushes queued commands with sortOrder <= maxSortOrder while retaining higher layers for later passes.
        void FlushUpTo(ID3D11DeviceContext* dc, float screenW, float screenH, std::int32_t maxSortOrder) noexcept;

        // Sorts queued commands by (sortOrder, texture), uploads one dynamic VB, and flushes minimal draw calls.
        void Flush(ID3D11DeviceContext* dc, float screenW, float screenH) noexcept;

        // Releases GPU resources cleanly on shutdown.
        void Shutdown() noexcept;

    private:
        struct Vertex
        {
            DirectX::XMFLOAT3 position{ 0.0f, 0.0f, 0.0f };
            DirectX::XMFLOAT4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
            DirectX::XMFLOAT2 texcoord{ 0.0f, 0.0f };
        };

        struct DrawBatch
        {
            ID3D11ShaderResourceView* srv{ nullptr };
            UINT                      startVertex{ 0 };
            UINT                      vertexCount{ 0 };
        };

        UI2DBatcher() = default;
        ~UI2DBatcher() = default;

        void EnsureInitialized(ID3D11Device* device) noexcept;

        Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vertexShader{};
        Microsoft::WRL::ComPtr<ID3D11PixelShader>  m_pixelShader{};
        Microsoft::WRL::ComPtr<ID3D11InputLayout>  m_inputLayout{};
        Microsoft::WRL::ComPtr<ID3D11Buffer>       m_vertexBuffer{};
        Microsoft::WRL::ComPtr<ID3D11SamplerState> m_linearSampler{};

        // Pre-allocated frame scratch buffers
        std::vector<UIDrawCommand> m_commands{};
        std::vector<Vertex>        m_vertices{};
        std::vector<DrawBatch>     m_batches{};

        std::uint32_t m_nextSequence{ 0 };
        bool          m_isInitialized{ false };
    };
}