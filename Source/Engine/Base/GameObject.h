#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "IComponent.h"
#include "Transform.h"

// Represents a node in the Scene Graph. Owns its components and children.
class GameObject
{
public:
    // Mark explicit to prevent accidental implicit conversions from string literals
    explicit GameObject(std::string_view name = "GameObject") noexcept;
    ~GameObject() = default;

    // Delete copy semantics. A GameObject owns unique resources (children/components),
    // so it cannot be trivially copied.
    GameObject(const GameObject&) = delete;
    GameObject& operator=(const GameObject&) = delete;

    // Move semantics are allowed
    GameObject(GameObject&&) = default;
    GameObject& operator=(GameObject&&) = default;

    // Recursively updates this object, its components, and its children
    void Update(float dt);

    // Recursively late-updates this object, its components, and its children
    void LateUpdate(float dt);

    // Recursively renders this object and all its children
    void Render(class ModelRenderer* renderer);

    // Recursively renders post-tonemap 2D UI components on this object and its children
    void RenderUI(struct ID3D11DeviceContext* dc, float screenW, float screenH);

    // Recursively draws debug gizmos for this object and all its children
    void DrawGizmo(const GizmoContext& ctx) noexcept;

    // Iterates over components to draw their ImGui Inspector UI
    void DrawInspector();

    // Hierarchy / Tree Operations 
    void AddChild(std::unique_ptr<GameObject> child);

    // Removes and returns unique ownership of a specific child node without destroying it
    [[nodiscard]] std::unique_ptr<GameObject> RemoveChild(GameObject* child) noexcept;

    // Creates an exact deep-copy duplicate of this GameObject, its components, and its children
    [[nodiscard]] std::unique_ptr<GameObject> Clone() const;

    // Clears all child nodes, safely destroying their memory and components
    void ClearChildren() noexcept { m_children.clear(); }

    // Changing parents requires reparenting logic to maintain tree integrity.
    void SetParent(GameObject* newParent) noexcept;

    // Directly attaches a pre-instantiated component (used by ComponentRegistry)
    void AddComponent(std::unique_ptr<IComponent> component)
    {
        if (!component) return;

        // Prevent duplicate instances of the same component type 
        for (auto& existing : m_components)
        {
            if (std::string_view{ existing->GetTypeName() } == component->GetTypeName())
            {
                // If it already exists, discard the new one and use the existing memory space
                return;
            }
        }

        component->OnAttach(this);
        m_components.push_back(std::move(component));
    }

    [[nodiscard]] const std::vector<std::unique_ptr<GameObject>>& GetChildren() const noexcept { return m_children; }
    [[nodiscard]] const std::vector<std::unique_ptr<IComponent>>& GetComponents() const noexcept { return m_components; }
    [[nodiscard]] GameObject* GetParent() const noexcept { return m_parent; }

    // Variadic template function to forward arguments perfectly to the component constructor
    template<typename T, typename... Args>
    T* AddComponent(Args&&... args);

    // Retrieves the first component of type T, or nullptr if none exists
    template<typename T>
    [[nodiscard]] T* GetComponent() const noexcept;

    // Getters / Setters 
    [[nodiscard]] const std::string& GetName() const noexcept { return m_name; }
    void SetName(std::string_view name) { m_name = name; }

    [[nodiscard]] bool IsActive() const noexcept { return m_isActive; }
    void SetActive(bool active) noexcept { m_isActive = active; }

    // Transform is deliberately public for direct access 
    Transform transform{};

    // Transforms
    [[nodiscard]] DirectX::XMFLOAT3 GetPosition() const noexcept { return transform.position; }
    [[nodiscard]] DirectX::XMFLOAT3 GetRotation() const noexcept { return transform.rotation; }
    [[nodiscard]] DirectX::XMFLOAT3 GetScale() const noexcept { return transform.scale; }

    void SetPosition(const DirectX::XMFLOAT3& pos) noexcept
    {
        transform.position = pos;
    }

    void SetRotation(const DirectX::XMFLOAT3& rot) noexcept
    {
        transform.rotation = rot;
    }

    void SetScale(const DirectX::XMFLOAT3& scl) noexcept
    {
        transform.scale = scl;
    }

    // Marks this object to be destroyed and erased at the start of the next frame
    void Destroy() noexcept { m_isDestroyed = true; }
    [[nodiscard]] bool IsDestroyed() const noexcept { return m_isDestroyed; }

private:
    std::string m_name{};
    bool m_isActive{ true };
    bool m_isDestroyed{ false };
    GameObject* m_parent{ nullptr }; // Non-owning raw pointer (parent outlives child)

    std::vector<std::unique_ptr<GameObject>> m_children{};
    std::vector<std::unique_ptr<IComponent>> m_components{};
};

// Template Implementations 

template<typename T, typename... Args>
T* GameObject::AddComponent(Args&&... args)
{
    // Construct the component via std::make_unique, passing any arguments directly to T's constructor
    auto component{ std::make_unique<T>(std::forward<Args>(args)...) };

    T* rawPtr{ component.get() };
    component->OnAttach(this);

    m_components.push_back(std::move(component));
    return rawPtr;
}

template<typename T>
T* GameObject::GetComponent() const noexcept
{
    for (const auto& component : m_components)
    {
        // dynamic_cast safely checks if the component is of type T (or derived from T)
        if (T * casted{ dynamic_cast<T*>(component.get()) })
        {
            return casted;
        }
    }
    return nullptr;
}