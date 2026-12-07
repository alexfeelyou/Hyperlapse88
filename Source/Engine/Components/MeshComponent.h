#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <memory>
#include <string>
#include <vector>
#include <wrl/client.h>
#include "System/ModelRenderer.h" 
#include "GameObject.h"
#include "IComponent.h"

// Forward declaration 
class Model; 

// Handles binding a 3D Model to a GameObject and rendering it to the scene
class MeshComponent final : public IComponent
{
public:
    // Default constructor required for the ComponentRegistry factory
    MeshComponent() = default;

    // Explicitly require a model pointer; a mesh component is useless without geometry.
    explicit MeshComponent(std::shared_ptr<Model> model) noexcept;
    ~MeshComponent() override = default;

    MeshComponent(const MeshComponent&) = delete;
    MeshComponent& operator=(const MeshComponent&) = delete;

    void Render(ModelRenderer* renderer) override;
    void DrawInspector() override;

    void Serialize(nlohmann::json& outJson) const override;
    void Deserialize(const nlohmann::json& inJson) override;

    [[nodiscard]] const char* GetTypeName() const noexcept override { return "MeshComponent"; }

    // Mutators
    void SetColor(const DirectX::XMFLOAT4& color) noexcept { m_color = color; }

    void SetModel(std::shared_ptr<Model> model, std::string_view path = "") noexcept;
    [[nodiscard]] std::shared_ptr<Model> GetModel() const noexcept { return m_model; }

    [[nodiscard]] const std::vector<Material>& GetMaterials() const noexcept { return m_materials; }
    [[nodiscard]] std::vector<Material>& GetMaterials() noexcept { return m_materials; }

    void SetFlatUnlit(bool enabled) noexcept { m_flatUnlit = enabled; }
    [[nodiscard]] bool IsFlatUnlit() const noexcept { return m_flatUnlit; }

private:
    std::shared_ptr<Model>  m_model{};
    std::string             m_modelPath{ "None" }; // Tracks the loaded asset path
    std::vector<Material>   m_materials{};        // Per-instance material overrides
    std::vector<Material>   m_flatMaterials{};    // Scratch overrides for flat rendering
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_flatWhiteSRV{};

    DirectX::XMFLOAT4       m_color{ 1.0f, 1.0f, 1.0f, 1.0f };
    bool                    m_flatUnlit{ false };

    DirectX::XMFLOAT4X4     m_previousWorldMatrix{};
    bool                    m_hasPreviousWorldMatrix{ false }; // first frame after spawn has no valid history yet
};