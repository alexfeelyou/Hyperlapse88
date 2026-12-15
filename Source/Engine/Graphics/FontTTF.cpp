#define STB_TRUETYPE_IMPLEMENTATION
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include "FontTTF.h"
#include "StringHash.h"

namespace
{
    inline constexpr std::uint32_t kSdfCacheMagic{ 0x53444643u }; // 'SDFC'
    inline constexpr std::uint32_t kSdfCacheVersion{ 1u };

    struct SdfCacheHeader
    {
        std::uint32_t magic{ kSdfCacheMagic };
        std::uint32_t version{ kSdfCacheVersion };
        std::uint32_t atlasSize{ 0u };
        std::uint32_t glyphCount{ 0u };
    };

    struct SdfCacheGlyphRecord
    {
        std::uint32_t      codepoint{ 0u };
        FontTTF::GlyphInfo glyph{};
    };

    // Content-addressed 64-bit rapidhash key combining font binary bytes, codepoints, and atlas dimension
    [[nodiscard]] std::uint64_t ComputeSdfCacheHash(
        const std::vector<unsigned char>& ttfBuffer,
        std::uint32_t atlasSize,
        const std::vector<uint32_t>& codepoints) noexcept
    {
        const std::uint64_t fontBytesHash{
            ttfBuffer.empty() ? 0ull : Core::BufferHash(ttfBuffer.data(), ttfBuffer.size())
        };
        const std::uint64_t codepointsHash{
            codepoints.empty() ? 0ull : Core::BufferHash(codepoints.data(), codepoints.size() * sizeof(uint32_t))
        };
        const std::array<std::uint64_t, 3> keyInputs{
            fontBytesHash,
            codepointsHash,
            static_cast<std::uint64_t>(atlasSize)
        };
        return Core::BufferHash(keyInputs.data(), sizeof(keyInputs));
    }

    [[nodiscard]] std::string BuildSdfCachePath(std::uint64_t hash)
    {
        char buffer[96]{};
        std::snprintf(buffer, sizeof(buffer), "Data/Cache/FontSDF_%016llX.bin", static_cast<unsigned long long>(hash));
        return std::string{ buffer };
    }
}

FontTTF::FontTTF() {}

bool FontTTF::Initialize(const std::string& ttfPath, float fontSize, const std::vector<uint32_t>& customCodepoints)
{
    std::ifstream file{ ttfPath, std::ios::binary | std::ios::ate };
    if (!file.is_open()) return false;

    const std::streamsize size{ file.tellg() };
    if (size <= 0) return false;
    file.seekg(0, std::ios::beg);

    std::vector<unsigned char> ttfBuffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(ttfBuffer.data()), size)) return false;

    const std::vector<uint32_t> codepoints{ GenerateDefaultGlyphList(customCodepoints) };
    const std::uint32_t atlasDim{ static_cast<std::uint32_t>(m_atlasSize) };
    const std::size_t atlasByteCount{ static_cast<std::size_t>(atlasDim) * static_cast<std::size_t>(atlasDim) };
    std::vector<unsigned char> atlasPixels(atlasByteCount, 0u);

    m_glyphDatabase.clear();
    m_baseFontSize = (std::max)(8.0f, fontSize);
    m_lineHeight = m_baseFontSize + 10.0f;

    // Logical metrics scale relative to the fixed SDF bake height so existing callers keep exact pixel sizing
    const float metricRatio{ m_baseFontSize / kSdfBakeSize };
    const std::uint64_t cacheHash{ ComputeSdfCacheHash(ttfBuffer, atlasDim, codepoints) };
    const std::string cachePath{ BuildSdfCachePath(cacheHash) };

    bool loadedFromCache{ false };
    {
        std::ifstream cacheFile{ cachePath, std::ios::binary };
        if (cacheFile.is_open())
        {
            SdfCacheHeader header{};
            if (cacheFile.read(reinterpret_cast<char*>(&header), sizeof(header)) &&
                header.magic == kSdfCacheMagic &&
                header.version == kSdfCacheVersion &&
                header.atlasSize == atlasDim)
            {
                std::vector<SdfCacheGlyphRecord> records(header.glyphCount);
                const bool recordsOk{
                    header.glyphCount == 0u ||
                    static_cast<bool>(cacheFile.read(
                        reinterpret_cast<char*>(records.data()),
                        static_cast<std::streamsize>(records.size() * sizeof(SdfCacheGlyphRecord))))
                };
                const bool pixelsOk{
                    static_cast<bool>(cacheFile.read(
                        reinterpret_cast<char*>(atlasPixels.data()),
                        static_cast<std::streamsize>(atlasByteCount)))
                };

                if (recordsOk && pixelsOk)
                {
                    m_glyphDatabase.reserve(records.size());
                    for (const auto& rec : records)
                    {
                        GlyphInfo scaled{ rec.glyph };
                        scaled.width *= metricRatio;
                        scaled.height *= metricRatio;
                        scaled.xOffset *= metricRatio;
                        scaled.yOffset *= metricRatio;
                        scaled.xAdvance *= metricRatio;
                        m_glyphDatabase[rec.codepoint] = scaled;
                    }
                    loadedFromCache = true;
                }
            }
        }
    }

    if (!loadedFromCache)
    {
        stbtt_fontinfo fontInfo{};
        const int fontOffset{ stbtt_GetFontOffsetForIndex(ttfBuffer.data(), 0) };
        if (fontOffset < 0 || !stbtt_InitFont(&fontInfo, ttfBuffer.data(), fontOffset)) return false;

        const float sdfScale{ stbtt_ScaleForPixelHeight(&fontInfo, kSdfBakeSize) };
        const float invAtlas{ 1.0f / static_cast<float>(atlasDim) };
        constexpr int kCellGutter{ 1 };

        int penX{ kCellGutter };
        int penY{ kCellGutter };
        int rowHeight{ 0 };

        std::vector<SdfCacheGlyphRecord> cacheRecords{};
        cacheRecords.reserve(codepoints.size());

        for (const uint32_t cp : codepoints)
        {
            const int glyphIdx{ stbtt_FindGlyphIndex(&fontInfo, static_cast<int>(cp)) };
            // Skip codepoints absent from this font 
            if (glyphIdx == 0 && cp != 32u) continue;

            int advanceRaw{ 0 };
            int lsbRaw{ 0 };
            stbtt_GetGlyphHMetrics(&fontInfo, glyphIdx, &advanceRaw, &lsbRaw);

            int sdfW{ 0 };
            int sdfH{ 0 };
            int xOff{ 0 };
            int yOff{ 0 };
            unsigned char* const sdfBitmap{
                stbtt_GetGlyphSDF(
                    &fontInfo,
                    sdfScale,
                    glyphIdx,
                    kSdfPadding,
                    kSdfOnEdgeValue,
                    kSdfPixelDistScale,
                    &sdfW, &sdfH, &xOff, &yOff)
            };

            GlyphInfo bakeGlyph{};
            bakeGlyph.xAdvance = static_cast<float>(advanceRaw) * sdfScale;

            if (sdfBitmap && sdfW > 0 && sdfH > 0)
            {
                if (penX + sdfW + kCellGutter > static_cast<int>(atlasDim))
                {
                    penX = kCellGutter;
                    penY += rowHeight + kCellGutter;
                    rowHeight = 0;
                }

                // Guard against atlas overflow without writing out of bounds
                if (penY + sdfH + kCellGutter <= static_cast<int>(atlasDim))
                {
                    for (int row{ 0 }; row < sdfH; ++row)
                    {
                        std::memcpy(
                            atlasPixels.data() + static_cast<std::size_t>(penY + row) * atlasDim + penX,
                            sdfBitmap + static_cast<std::size_t>(row) * sdfW,
                            static_cast<std::size_t>(sdfW));
                    }

                    bakeGlyph.u0 = static_cast<float>(penX) * invAtlas;
                    bakeGlyph.v0 = static_cast<float>(penY) * invAtlas;
                    bakeGlyph.u1 = static_cast<float>(penX + sdfW) * invAtlas;
                    bakeGlyph.v1 = static_cast<float>(penY + sdfH) * invAtlas;
                    bakeGlyph.width = static_cast<float>(sdfW);
                    bakeGlyph.height = static_cast<float>(sdfH);
                    bakeGlyph.xOffset = static_cast<float>(xOff);
                    bakeGlyph.yOffset = static_cast<float>(yOff);

                    penX += sdfW + kCellGutter;
                    rowHeight = (std::max)(rowHeight, sdfH);
                }
                stbtt_FreeSDF(sdfBitmap, nullptr);
            }
            else if (sdfBitmap)
            {
                stbtt_FreeSDF(sdfBitmap, nullptr);
            }

            cacheRecords.push_back(SdfCacheGlyphRecord{ cp, bakeGlyph });

            GlyphInfo scaled{ bakeGlyph };
            scaled.width *= metricRatio;
            scaled.height *= metricRatio;
            scaled.xOffset *= metricRatio;
            scaled.yOffset *= metricRatio;
            scaled.xAdvance *= metricRatio;
            m_glyphDatabase[cp] = scaled;
        }

        // Persist baked SDF atlas to disk 
        std::error_code ec{};
        std::filesystem::create_directories("Data/Cache", ec);
        std::ofstream cacheOut{ cachePath, std::ios::binary | std::ios::trunc };
        if (cacheOut.is_open())
        {
            const SdfCacheHeader header{
                kSdfCacheMagic,
                kSdfCacheVersion,
                atlasDim,
                static_cast<std::uint32_t>(cacheRecords.size())
            };
            cacheOut.write(reinterpret_cast<const char*>(&header), sizeof(header));
            if (!cacheRecords.empty())
            {
                cacheOut.write(
                    reinterpret_cast<const char*>(cacheRecords.data()),
                    static_cast<std::streamsize>(cacheRecords.size() * sizeof(SdfCacheGlyphRecord)));
            }
            cacheOut.write(
                reinterpret_cast<const char*>(atlasPixels.data()),
                static_cast<std::streamsize>(atlasByteCount));
        }
    }

    auto* const device{ Graphics::Instance().GetDevice() };
    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = atlasDim;
    texDesc.Height = atlasDim;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_IMMUTABLE;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA subData{};
    subData.pSysMem = atlasPixels.data();
    subData.SysMemPitch = atlasDim;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture{};
    HRESULT hr{ device->CreateTexture2D(&texDesc, &subData, texture.GetAddressOf()) };
    if (FAILED(hr)) return false;

    hr = device->CreateShaderResourceView(texture.Get(), nullptr, m_textureSRV.GetAddressOf());
    if (FAILED(hr)) return false;

    CreateShadersAndBuffers(device);
    return true;
}

std::vector<uint32_t> FontTTF::GenerateDefaultGlyphList(const std::vector<uint32_t>& customKanji)
{
    std::vector<uint32_t> list;
    list.reserve(22000);

    // Basic ASCII 
    for (uint32_t cp = 32; cp <= 126; ++cp) list.push_back(cp);

    // CJK Symbols & Punctuation (〜, 。, 、, 「」)
    for (uint32_t cp = 0x3000; cp <= 0x303F; ++cp) list.push_back(cp);

    // Hiragana 
    for (uint32_t cp = 0x3040; cp <= 0x309F; ++cp) list.push_back(cp);

    // Katakana 
    for (uint32_t cp = 0x30A0; cp <= 0x30FF; ++cp) list.push_back(cp);

    // Fullwidth ASCII & Halfwidth Katakana Forms
    for (uint32_t cp = 0xFF00; cp <= 0xFFEF; ++cp) list.push_back(cp);

    // All Standard Japanese Kanji (CJK Unified Ideographs U+4E00..U+9FFF)
    for (uint32_t cp = 0x4E00; cp <= 0x9FFF; ++cp) list.push_back(cp);

    // Any extra custom codepoints outside standard blocks
    for (uint32_t cp : customKanji) {
        if (cp < 0x4E00 || cp > 0x9FFF) {
            if (std::find(list.begin(), list.end(), cp) == list.end()) {
                list.push_back(cp);
            }
        }
    }
    return list;
}

uint32_t FontTTF::DecodeUTF8(std::string_view str, size_t& i) const noexcept
{
    unsigned char c = static_cast<unsigned char>(str[i]);
    if (c < 0x80) { i += 1; return c; }
    if ((c & 0xE0) == 0xC0) {
        if (i + 1 >= str.size()) { i += 1; return 0; }
        uint32_t res = ((c & 0x1F) << 6) | (str[i + 1] & 0x3F);
        i += 2; return res;
    }
    if ((c & 0xF0) == 0xE0) {
        if (i + 2 >= str.size()) { i += 1; return 0; }
        uint32_t res = ((c & 0x0F) << 12) | ((str[i + 1] & 0x3F) << 6) | (str[i + 2] & 0x3F);
        i += 3; return res;
    }
    if ((c & 0xF8) == 0xF0) {
        if (i + 3 >= str.size()) { i += 1; return 0; }
        uint32_t res = ((c & 0x07) << 18) | ((str[i + 1] & 0x3F) << 12) | ((str[i + 2] & 0x3F) << 6) | (str[i + 3] & 0x3F);
        i += 4; return res;
    }
    i += 1; return 0;
}

void FontTTF::CreateShadersAndBuffers(ID3D11Device* device)
{
    D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };

    GpuResourceUtils::LoadVertexShader(device, "Data/Shader/SpriteVS.cso", layoutDesc, ARRAYSIZE(layoutDesc), m_inputLayout.GetAddressOf(), m_vertexShader.GetAddressOf());
    GpuResourceUtils::LoadPixelShader(device, "Data/Shader/FontSDFPS.cso", m_pixelShader.GetAddressOf());

    D3D11_BUFFER_DESC bufDesc{};
    bufDesc.ByteWidth = static_cast<UINT>(sizeof(FontVertex) * 6 * kMaxChars); // 1 Character = 2 Triangles (6 Vertex List)
    bufDesc.Usage = D3D11_USAGE_DYNAMIC;
    bufDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bufDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    HRESULT hr{ device->CreateBuffer(&bufDesc, nullptr, m_vertexBuffer.GetAddressOf()) };
    _ASSERT_EXPR(SUCCEEDED(hr), HRTrace(hr));

    m_vertexScratch.reserve(6 * 256);

    // Create a dedicated blend state for Font rendering to avoid relying on external context state
    {
        D3D11_BLEND_DESC blendDesc{};
        blendDesc.RenderTarget[0].BlendEnable = TRUE;
        blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

        hr = device->CreateBlendState(&blendDesc, m_blendState.GetAddressOf());
        _ASSERT_EXPR(SUCCEEDED(hr), HRTrace(hr));
    }

    // Create a dedicated linear clamp sampler so SDF bilinear reconstruction is never broken by a prior Point sampler
    {
        D3D11_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sampDesc.MinLOD = 0.0f;
        sampDesc.MaxLOD = 0.0f;

        hr = device->CreateSamplerState(&sampDesc, m_samplerState.GetAddressOf());
        _ASSERT_EXPR(SUCCEEDED(hr), HRTrace(hr));
    }
}

DirectX::XMFLOAT2 FontTTF::MeasureText(std::string_view utf8Text, float scale) const noexcept
{
    float lineWidth{ 0.0f };
    float maxWidth{ 0.0f };
    float totalHeight{ m_lineHeight * scale };

    size_t charIdx{ 0 };
    while (charIdx < utf8Text.size())
    {
        const uint32_t codepoint{ DecodeUTF8(utf8Text, charIdx) };
        if (codepoint == '\n')
        {
            maxWidth = (std::max)(maxWidth, lineWidth);
            lineWidth = 0.0f;
            totalHeight += m_lineHeight * scale;
            continue;
        }

        const auto it{ m_glyphDatabase.find(codepoint) };
        if (it == m_glyphDatabase.end()) continue;
        lineWidth += it->second.xAdvance * scale;
    }

    maxWidth = (std::max)(maxWidth, lineWidth);
    return { maxWidth, totalHeight };
}

void FontTTF::Draw(std::string_view utf8Text, float startX, float startY, float scale, DirectX::XMFLOAT4 color)
{
    if (utf8Text.empty() || !m_textureSRV) return;

    auto* const dc{ Graphics::Instance().GetDeviceContext() };
    D3D11_VIEWPORT viewport{};
    UINT numViewports{ 1 };
    dc->RSGetViewports(&numViewports, &viewport);
    const float invScreenW{ (viewport.Width > 0.0f) ? (2.0f / viewport.Width) : 0.0f };
    const float invScreenH{ (viewport.Height > 0.0f) ? (2.0f / viewport.Height) : 0.0f };

    m_vertexScratch.clear();
    float cursorX{ startX };
    float cursorY{ startY };

    size_t charIdx{ 0 };
    std::size_t drawnChars{ 0 };
    while (charIdx < utf8Text.size() && drawnChars < kMaxChars)
    {
        const uint32_t codepoint{ DecodeUTF8(utf8Text, charIdx) };

        if (codepoint == '\n')
        {
            cursorX = startX;
            cursorY += m_lineHeight * scale;
            continue;
        }

        const auto it{ m_glyphDatabase.find(codepoint) };
        if (it == m_glyphDatabase.end()) continue;
        const auto& glyph{ it->second };

        // Emit quad only for visible glyphs; whitespace still advances cursorX below
        if (glyph.width > 0.0f && glyph.height > 0.0f)
        {
            const float x0{ cursorX + (glyph.xOffset * scale) };
            const float y0{ cursorY + (glyph.yOffset * scale) };
            const float x1{ x0 + (glyph.width * scale) };
            const float y1{ y0 + (glyph.height * scale) };

            const float ndcX0{ (x0 * invScreenW) - 1.0f };
            const float ndcY0{ 1.0f - (y0 * invScreenH) };
            const float ndcX1{ (x1 * invScreenW) - 1.0f };
            const float ndcY1{ 1.0f - (y1 * invScreenH) };

            const FontVertex vTL{ { ndcX0, ndcY0, 0.0f }, color, { glyph.u0, glyph.v0 } };
            const FontVertex vTR{ { ndcX1, ndcY0, 0.0f }, color, { glyph.u1, glyph.v0 } };
            const FontVertex vBL{ { ndcX0, ndcY1, 0.0f }, color, { glyph.u0, glyph.v1 } };
            const FontVertex vBR{ { ndcX1, ndcY1, 0.0f }, color, { glyph.u1, glyph.v1 } };

            m_vertexScratch.push_back(vTL); m_vertexScratch.push_back(vTR); m_vertexScratch.push_back(vBL);
            m_vertexScratch.push_back(vTR); m_vertexScratch.push_back(vBR); m_vertexScratch.push_back(vBL);
            ++drawnChars;
        }

        cursorX += glyph.xAdvance * scale;
    }

    if (m_vertexScratch.empty()) return;

    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(dc->Map(m_vertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
    {
        memcpy(ms.pData, m_vertexScratch.data(), sizeof(FontVertex) * m_vertexScratch.size());
        dc->Unmap(m_vertexBuffer.Get(), 0);
    }

    const UINT stride{ sizeof(FontVertex) };
    const UINT offset{ 0 };
    dc->IASetVertexBuffers(0, 1, m_vertexBuffer.GetAddressOf(), &stride, &offset);
    dc->IASetInputLayout(m_inputLayout.Get());
    dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    dc->VSSetShader(m_vertexShader.Get(), nullptr, 0);
    dc->PSSetShader(m_pixelShader.Get(), nullptr, 0);
    dc->PSSetShaderResources(0, 1, m_textureSRV.GetAddressOf());

    BindRenderState(dc);

    dc->Draw(static_cast<UINT>(m_vertexScratch.size()), 0);
}

void FontTTF::Draw3D(std::string_view utf8Text, const Camera* camera, DirectX::XMFLOAT3 worldPos, float scale, DirectX::XMFLOAT4 color)
{
    if (utf8Text.empty() || !m_textureSRV || !camera) return;

    m_vertexScratch.clear();
    float cursorX = 0.0f;
    float cursorY = 0.0f;

    using namespace DirectX;

    XMMATRIX matVP = XMLoadFloat4x4(&camera->GetView()) * XMLoadFloat4x4(&camera->GetProjection());

    size_t charIdx = 0;
    while (charIdx < utf8Text.size()) {
        uint32_t codepoint = DecodeUTF8(utf8Text, charIdx);
        if (codepoint == '\n') {
            cursorX = 0.0f;
            cursorY -= m_lineHeight * scale;
            continue;
        }

        const auto it{ m_glyphDatabase.find(codepoint) };
        if (it == m_glyphDatabase.end()) continue;
        const auto& glyph{ it->second };

        if (glyph.width > 0.0f && glyph.height > 0.0f)
        {
            const float x0{ cursorX + (glyph.xOffset * scale) };
            const float y0{ cursorY - (glyph.yOffset * scale) };
            const float x1{ x0 + (glyph.width * scale) };
            const float y1{ y0 - (glyph.height * scale) };

            const XMFLOAT3 localPos[4]{
                { x0, 0.0f, y0 }, // TL 
                { x1, 0.0f, y0 }, // TR 
                { x0, 0.0f, y1 }, // BL 
                { x1, 0.0f, y1 }  // BR 
            };

            FontVertex v[4]{};
            for (int i{ 0 }; i < 4; ++i)
            {
                const XMVECTOR vPos{ XMLoadFloat3(&localPos[i]) + XMLoadFloat3(&worldPos) };
                const XMVECTOR vClip{ XMVector3Transform(vPos, matVP) };

                float vW{ XMVectorGetW(vClip) };
                if (vW < 0.0001f) vW = 0.0001f;

                XMStoreFloat3(&v[i].position, vClip / vW);
                v[i].color = color;
            }

            v[0].texcoord = { glyph.u0, glyph.v0 };
            v[1].texcoord = { glyph.u1, glyph.v0 };
            v[2].texcoord = { glyph.u0, glyph.v1 };
            v[3].texcoord = { glyph.u1, glyph.v1 };

            m_vertexScratch.push_back(v[0]); m_vertexScratch.push_back(v[1]); m_vertexScratch.push_back(v[2]);
            m_vertexScratch.push_back(v[1]); m_vertexScratch.push_back(v[3]); m_vertexScratch.push_back(v[2]);
        }

        cursorX += glyph.xAdvance * scale;
        if (m_vertexScratch.size() >= kMaxChars * 6) break;
    }

    if (m_vertexScratch.empty()) return;

    auto* const dc{ Graphics::Instance().GetDeviceContext() };
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(dc->Map(m_vertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
    {
        memcpy(ms.pData, m_vertexScratch.data(), sizeof(FontVertex) * m_vertexScratch.size());
        dc->Unmap(m_vertexBuffer.Get(), 0);
    }

    const UINT stride{ sizeof(FontVertex) };
    const UINT offset{ 0 };
    dc->IASetVertexBuffers(0, 1, m_vertexBuffer.GetAddressOf(), &stride, &offset);
    dc->IASetInputLayout(m_inputLayout.Get());
    dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    dc->VSSetShader(m_vertexShader.Get(), nullptr, 0);
    dc->PSSetShader(m_pixelShader.Get(), nullptr, 0);
    dc->PSSetShaderResources(0, 1, m_textureSRV.GetAddressOf());

    BindRenderState(dc);

    dc->Draw(static_cast<UINT>(m_vertexScratch.size()), 0);
}

void FontTTF::BindRenderState(ID3D11DeviceContext* dc) const
{
    // Straight alpha blending + dedicated linear sampler required for SDF curve interpolation
    constexpr float blendFactor[4]{ 0.0f, 0.0f, 0.0f, 0.0f };
    dc->OMSetBlendState(m_blendState.Get(), blendFactor, 0xFFFFFFFF);
    dc->PSSetSamplers(0, 1, m_samplerState.GetAddressOf());
}