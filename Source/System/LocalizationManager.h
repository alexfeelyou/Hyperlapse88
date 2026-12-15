#pragma once

#include <cstdint>
#include <string_view>

enum class Language : std::uint8_t
{
    english = 0,
    japanese,
    count
};

// Lightweight global language state shared across scenes without coupling UI components
class LocalizationManager final
{
public:
    [[nodiscard]] static LocalizationManager& Instance() noexcept
    {
        static LocalizationManager s_instance{};
        return s_instance;
    }

    LocalizationManager(const LocalizationManager&) = delete;
    LocalizationManager& operator=(const LocalizationManager&) = delete;
    LocalizationManager(LocalizationManager&&) = delete;
    LocalizationManager& operator=(LocalizationManager&&) = delete;

    [[nodiscard]] Language GetLanguage() const noexcept { return m_language; }
    void SetLanguage(Language lang) noexcept
    {
        if (lang < Language::count)
        {
            m_language = lang;
        }
    }

    void ToggleLanguage() noexcept
    {
        m_language = (m_language == Language::japanese) ? Language::english : Language::japanese;
    }

    [[nodiscard]] static constexpr std::string_view GetOptionDisplayLabel(Language lang) noexcept
    {
        switch (lang)
        {
        case Language::english:  return "< ENGLISH >";
        case Language::japanese: return "< JAPANESE >";
        default:                 return "< JAPANESE >";
        }
    }

private:
    LocalizationManager() noexcept = default;
    ~LocalizationManager() = default;

    // Default to Japanese as requested
    Language m_language{ Language::japanese };
};