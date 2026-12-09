#include "Primitive.h"
#include <string>  
#include <cmath>
#include <cassert>
#include <vector>  
#include <cstdio>  

Primitive::Primitive(ID3D11Device* device)
{
    batchVertices.reserve(MAX_VERTICES);

    // Create vertex buffer (Dynamic)
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = sizeof(Vertex) * MAX_VERTICES;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device->CreateBuffer(&bd, nullptr, vertexBuffer.GetAddressOf());

    // Load Shaders 
    auto LoadShader = [&](const std::wstring& filename, std::vector<char>& buffer) {
        FILE* fp = nullptr;
        _wfopen_s(&fp, filename.c_str(), L"rb");
        if (!fp) return false;
        fseek(fp, 0, SEEK_END);
        long size = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        buffer.resize(size);
        fread(buffer.data(), 1, size, fp);
        fclose(fp);
        return true;
        };

    std::vector<char> vsBlob, psBlob;
    if (LoadShader(L"Data/Shader/primitive_vs.cso", vsBlob)) {
        device->CreateVertexShader(vsBlob.data(), vsBlob.size(), nullptr, vertexShader.GetAddressOf());

        // Input Layout
        D3D11_INPUT_ELEMENT_DESC layout[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        device->CreateInputLayout(layout, 2, vsBlob.data(), vsBlob.size(), inputLayout.GetAddressOf());
    }

    if (LoadShader(L"Data/Shader/primitive_ps.cso", psBlob)) {
        device->CreatePixelShader(psBlob.data(), psBlob.size(), nullptr, pixelShader.GetAddressOf());
    }

    // Rasterizer State
    D3D11_RASTERIZER_DESC rsDesc = {};
    rsDesc.FillMode = D3D11_FILL_SOLID;
    rsDesc.CullMode = D3D11_CULL_NONE;
    rsDesc.FrontCounterClockwise = false;
    device->CreateRasterizerState(&rsDesc, rasterizerState.GetAddressOf());

    // Depth Stencil (Disable Z-Buffer for 2D)
    D3D11_DEPTH_STENCIL_DESC dsDesc = {};
    dsDesc.DepthEnable = FALSE;
    device->CreateDepthStencilState(&dsDesc, depthStencilState.GetAddressOf());
}

Primitive::~Primitive() {}

void Primitive::Rect(float x, float y, float w, float h, float cx, float cy, float angle, float r, float g, float b, float a)
{
    Rect(VECTOR2{ x, y }, VECTOR2{ w, h }, VECTOR2{ cx, cy }, angle, VECTOR4{ r, g, b, a });
}

void Primitive::Rect(const VECTOR2& position, const VECTOR2& size, const VECTOR2& center, float angle, const VECTOR4& color)
{
    DrawRectInternal(position, size, center, angle, color);
}

void Primitive::Line(float x1, float y1, float x2, float y2, float width, float r, float g, float b, float a)
{
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    float angle = atan2f(dy, dx);

    Rect(x1, y1, len, width, 0, width * 0.5f, angle, r, g, b, a);
}

void Primitive::Circle(float x, float y, float radius, float r, float g, float b, float a, int segments)
{
    if (segments < 3 || radius <= 0.0f) return;

    const VECTOR4 color{ r, g, b, a };
    const VECTOR3 center{ x, y, 0.0f };
    const float step{ DirectX::XM_2PI / static_cast<float>(segments) };

    for (int i{ 0 }; i < segments; ++i)
    {
        const float a0{ step * static_cast<float>(i) };
        const float a1{ step * static_cast<float>(i + 1) };

        const VECTOR3 p0{ x + (std::cos(a0) * radius), y + (std::sin(a0) * radius), 0.0f };
        const VECTOR3 p1{ x + (std::cos(a1) * radius), y + (std::sin(a1) * radius), 0.0f };

        batchVertices.push_back({ center, color });
        batchVertices.push_back({ p0, color });
        batchVertices.push_back({ p1, color });
    }
}

void Primitive::Ring(float x, float y, float innerRadius, float outerRadius, float r, float g, float b, float a, int segments)
{
    if (segments < 3 || outerRadius <= innerRadius || outerRadius <= 0.0f) return;

    const float clampedInner{ (std::max)(0.0f, innerRadius) };
    constexpr float featherPx{ 1.25f };
    const float aaInner{ (std::max)(0.0f, clampedInner - featherPx) };
    const float aaOuter{ outerRadius + featherPx };

    const VECTOR4 coreColor{ r, g, b, a };
    const VECTOR4 edgeColor{ r, g, b, 0.0f };
    const float step{ DirectX::XM_2PI / static_cast<float>(segments) };

    auto emitQuad = [&](const VECTOR3& i0, const VECTOR3& o0, const VECTOR3& i1, const VECTOR3& o1,
        const VECTOR4& cInner, const VECTOR4& cOuter)
        {
            batchVertices.push_back({ i0, cInner });
            batchVertices.push_back({ o0, cOuter });
            batchVertices.push_back({ i1, cInner });

            batchVertices.push_back({ o0, cOuter });
            batchVertices.push_back({ o1, cOuter });
            batchVertices.push_back({ i1, cInner });
        };

    for (int i{ 0 }; i < segments; ++i)
    {
        const float a0{ step * static_cast<float>(i) };
        const float a1{ step * static_cast<float>(i + 1) };

        const float cos0{ std::cos(a0) };
        const float sin0{ std::sin(a0) };
        const float cos1{ std::cos(a1) };
        const float sin1{ std::sin(a1) };

        const VECTOR3 pIn0{ x + (cos0 * clampedInner), y + (sin0 * clampedInner), 0.0f };
        const VECTOR3 pIn1{ x + (cos1 * clampedInner), y + (sin1 * clampedInner), 0.0f };
        const VECTOR3 pOut0{ x + (cos0 * outerRadius), y + (sin0 * outerRadius), 0.0f };
        const VECTOR3 pOut1{ x + (cos1 * outerRadius), y + (sin1 * outerRadius), 0.0f };

        // Solid ring core
        emitQuad(pIn0, pOut0, pIn1, pOut1, coreColor, coreColor);

        // Outer 1.25px anti-aliased feather skirt
        const VECTOR3 pAaOut0{ x + (cos0 * aaOuter), y + (sin0 * aaOuter), 0.0f };
        const VECTOR3 pAaOut1{ x + (cos1 * aaOuter), y + (sin1 * aaOuter), 0.0f };
        emitQuad(pOut0, pAaOut0, pOut1, pAaOut1, coreColor, edgeColor);

        // Inner 1.25px anti-aliased feather skirt
        if (clampedInner > featherPx)
        {
            const VECTOR3 pAaIn0{ x + (cos0 * aaInner), y + (sin0 * aaInner), 0.0f };
            const VECTOR3 pAaIn1{ x + (cos1 * aaInner), y + (sin1 * aaInner), 0.0f };
            emitQuad(pAaIn0, pIn0, pAaIn1, pIn1, edgeColor, coreColor);
        }
    }
}

void Primitive::Triangle(float x1, float y1, float x2, float y2, float x3, float y3, float r, float g, float b, float a)
{
    // Use brace initialization for the color vector
    const VECTOR4 color{ r, g, b, a };

    // Push exactly 3 vertices to form one triangle in the batch
    batchVertices.push_back({ {x1, y1, 0.0f}, color });
    batchVertices.push_back({ {x2, y2, 0.0f}, color });
    batchVertices.push_back({ {x3, y3, 0.0f}, color });
}

void Primitive::DrawRectInternal(const VECTOR2& pos, const VECTOR2& size, const VECTOR2& center, float angle, const VECTOR4& color)
{
    float cosA = cosf(angle);
    float sinA = sinf(angle);

    // TL
    float x1 = -center.x;           float y1 = -center.y;
    // TR
    float x2 = -center.x + size.x;  float y2 = -center.y;
    // BL
    float x3 = -center.x;           float y3 = -center.y + size.y;
    // BR
    float x4 = -center.x + size.x;  float y4 = -center.y + size.y;

    auto Transform = [&](float x, float y) -> Vertex {
        Vertex v;
        v.position = {
            pos.x + (x * cosA - y * sinA),
            pos.y + (x * sinA + y * cosA),
            0.0f
        };
        v.color = color;
        return v;
        };

    Vertex vTL = Transform(x1, y1);
    Vertex vTR = Transform(x2, y2);
    Vertex vBL = Transform(x3, y3);
    Vertex vBR = Transform(x4, y4);

    // PUSH 6 VERTEX (TRIANGLE LIST)
    // Triangle 1 (TL -> TR -> BL)
    batchVertices.push_back(vTL);
    batchVertices.push_back(vTR);
    batchVertices.push_back(vBL);

    // Triangle 2 (TR -> BR -> BL)
    batchVertices.push_back(vTR);
    batchVertices.push_back(vBR);
    batchVertices.push_back(vBL);
}

void Primitive::Render(ID3D11DeviceContext* context)
{
    if (batchVertices.empty()) return;

    UINT num = 1;
    D3D11_VIEWPORT vp{};
    context->RSGetViewports(&num, &vp);
    const float screenW{ vp.Width };
    const float screenH{ vp.Height };
    if (screenW <= 0.0f || screenH <= 0.0f)
    {
        batchVertices.clear();
        return;
    }

    UINT stride = sizeof(Vertex);
    UINT offset = 0;
    context->IASetVertexBuffers(0, 1, vertexBuffer.GetAddressOf(), &stride, &offset);
    context->IASetInputLayout(inputLayout.Get());
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    context->VSSetShader(vertexShader.Get(), nullptr, 0);
    context->PSSetShader(pixelShader.Get(), nullptr, 0);
    context->RSSetState(rasterizerState.Get());
    context->OMSetDepthStencilState(depthStencilState.Get(), 0);

    const size_t totalVertices{ batchVertices.size() };
    size_t startIndex{ 0 };

    while (startIndex < totalVertices)
    {
        // Round chunk size down to a multiple of 3 so triangles are never split across draw calls
        const size_t maxChunk{ (MAX_VERTICES / 3) * 3 };
        const size_t chunkCount{ (std::min)(maxChunk, totalVertices - startIndex) };

        D3D11_MAPPED_SUBRESOURCE msr{};
        if (SUCCEEDED(context->Map(vertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &msr)))
        {
            Vertex* ptr{ static_cast<Vertex*>(msr.pData) };
            for (size_t i{ 0 }; i < chunkCount; ++i)
            {
                Vertex finalV{ batchVertices[startIndex + i] };
                finalV.position.x = (finalV.position.x / screenW) * 2.0f - 1.0f;
                finalV.position.y = -((finalV.position.y / screenH) * 2.0f - 1.0f);
                *ptr++ = finalV;
            }
            context->Unmap(vertexBuffer.Get(), 0);
        }

        context->Draw(static_cast<UINT>(chunkCount), 0);
        startIndex += chunkCount;
    }

    batchVertices.clear();
}