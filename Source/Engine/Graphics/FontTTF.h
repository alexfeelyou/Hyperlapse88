#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <fstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <wrl.h>
#include "System/GpuResourceUtils.h"
#include "System/Graphics.h"
#include "System/Misc.h"
#include "stb_truetype.h"

class Camera;

class FontTTF
{
public:
    struct GlyphInfo
    {
        float u0{ 0.0f }, v0{ 0.0f }, u1{ 0.0f }, v1{ 0.0f };
        float width{ 0.0f }, height{ 0.0f };
        float xOffset{ 0.0f }, yOffset{ 0.0f };
        float xAdvance{ 0.0f };
    };

    FontTTF();
    ~FontTTF() = default;

    bool Initialize(const std::string& ttfPath, float fontSize, const std::vector<uint32_t>& customCodepoints = {});
    void Draw(std::string_view utf8Text, float startX, float startY, float scale, DirectX::XMFLOAT4 color = { 1.0f, 1.0f, 1.0f, 1.0f });
    void Draw3D(std::string_view utf8Text, const Camera* camera, DirectX::XMFLOAT3 worldPos, float scale, DirectX::XMFLOAT4 color = { 1.0f, 1.0f, 1.0f, 1.0f });

    // Computes pixel width and height for alignment and hit-testing 
    [[nodiscard]] DirectX::XMFLOAT2 MeasureText(std::string_view utf8Text, float scale) const noexcept;

    // Returns the logical pixel size passed to Initialize() so callers can compute exact px scales
    [[nodiscard]] float GetBaseFontSize() const noexcept { return m_baseFontSize; }

    // Bind the dedicated blend and linear sampler states to prevent shared-state corruption
    void BindRenderState(ID3D11DeviceContext* dc) const;

private:
    struct FontVertex
    {
        DirectX::XMFLOAT3 position;
        DirectX::XMFLOAT4 color;
        DirectX::XMFLOAT2 texcoord;
    };

    static constexpr std::size_t kMaxChars{ 1000 };

    std::vector<uint32_t> GenerateDefaultGlyphList(const std::vector<uint32_t>& customKanji);
    uint32_t DecodeUTF8(std::string_view str, size_t& index) const noexcept;
    void CreateShadersAndBuffers(ID3D11Device* device);

private:
    static constexpr float         kSdfBakeSize{ 48.0f };
    static constexpr int           kSdfPadding{ 6 };
    static constexpr unsigned char kSdfOnEdgeValue{ 128 };
    static constexpr float         kSdfPixelDistScale{ static_cast<float>(kSdfOnEdgeValue) / static_cast<float>(kSdfPadding) };

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_textureSRV;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_vertexBuffer;
    Microsoft::WRL::ComPtr<ID3D11InputLayout>          m_inputLayout;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>         m_vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>          m_pixelShader;
    Microsoft::WRL::ComPtr<ID3D11BlendState>           m_blendState{};   // Dedicated blend state for safe text rendering
    Microsoft::WRL::ComPtr<ID3D11SamplerState>         m_samplerState{}; // Dedicated linear sampler required by SDF interpolation

    std::unordered_map<uint32_t, GlyphInfo> m_glyphDatabase;
    std::vector<FontVertex> m_vertexScratch{};
    float m_baseFontSize{ kSdfBakeSize };
    float m_lineHeight{ 0.0f };
    float m_atlasSize{ 2048.0f };
};