#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <imgui.h>
#include "System/AudioManager.h"
#include "System/GamePad.h"
#include "System/Graphics.h"
#include "System/Input.h"
#include "System/LocalizationManager.h"
#include "ComponentRegistry.h"
#include "EditorManager.h"
#include "Framework.h"
#include "SceneGame.h"
#include "SceneLoading.h"
#include "ScreenFadeSystem.h"
#include "TitleMenuComponent.h"
#include "UI2DBatcher.h"
#include "UIResizedWindow.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

REGISTER_COMPONENT(TitleMenuComponent)

namespace
{
    [[nodiscard]] constexpr float Lerp(float a, float b, float t) noexcept
    {
        return a + (b - a) * t;
    }

    [[nodiscard]] std::size_t NextUtf8ByteOffset(std::string_view text, std::size_t offset) noexcept
    {
        if (offset >= text.size()) return text.size();

        const unsigned char lead{ static_cast<unsigned char>(text[offset]) };
        std::size_t step{ 1 };
        if ((lead & 0x80) == 0x00)      step = 1;
        else if ((lead & 0xE0) == 0xC0) step = 2;
        else if ((lead & 0xF0) == 0xE0) step = 3;
        else if ((lead & 0xF8) == 0xF0) step = 4;

        return (std::min)(offset + step, text.size());
    }

    [[nodiscard]] std::size_t CountUtf8Codepoints(std::string_view text) noexcept
    {
        std::size_t count{ 0 };
        for (std::size_t offset{ 0 }; offset < text.size(); offset = NextUtf8ByteOffset(text, offset))
        {
            ++count;
        }
        return count;
    }

    // UTF-8 prefix slice for FontTTF::Draw
    [[nodiscard]] std::string_view Utf8PrefixView(std::string_view text, std::size_t codepointCount) noexcept
    {
        if (codepointCount == 0 || text.empty()) return {};

        std::size_t offset{ 0 };
        std::size_t count{ 0 };
        while (offset < text.size() && count < codepointCount)
        {
            offset = NextUtf8ByteOffset(text, offset);
            ++count;
        }
        return text.substr(0, offset);
    }

    bool InputStdString(const char* label, std::string& value)
    {
        char buffer[256]{};
        strncpy_s(buffer, sizeof(buffer), value.c_str(), _TRUNCATE);
        if (ImGui::InputText(label, buffer, sizeof(buffer)))
        {
            value = buffer;
            return true;
        }
        return false;
    }

    [[nodiscard]] std::string OpenFontFileDialog() noexcept
    {
        char filename[MAX_PATH]{ "" };
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "Font Files (*.ttf;*.otf)\0*.ttf;*.otf\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = filename;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

        if (!GetOpenFileNameA(&ofn))
        {
            return {};
        }

        std::error_code ec{};
        const std::filesystem::path absPath{ filename };
        const std::filesystem::path relPath{ std::filesystem::relative(absPath, std::filesystem::current_path(ec), ec) };
        if (!ec && !relPath.empty() && relPath.native().find(L"..") != 0)
        {
            return relPath.generic_string();
        }
        return absPath.generic_string();
    }

    bool InputFontWithBrowse(const char* label, std::string& pathValue)
    {
        ImGui::PushID(label);
        ImGui::PushItemWidth(-85.0f);
        bool changed{ InputStdString("##FontPath", pathValue) };
        ImGui::PopItemWidth();
        ImGui::SameLine();
        if (ImGui::Button("Browse..."))
        {
            const std::string chosen{ OpenFontFileDialog() };
            if (!chosen.empty())
            {
                pathValue = chosen;
                changed = true;
            }
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(label);
        ImGui::PopID();
        return changed;
    }

    // Computes horizontal draw origin from an anchor X and measured text width
    [[nodiscard]] constexpr float ComputeAlignedX(
        float anchorX,
        float textWidth,
        TitleMenuComponent::TextAlign align) noexcept
    {
        switch (align)
        {
        case TitleMenuComponent::TextAlign::center:
            return anchorX - (textWidth * 0.5f);
        case TitleMenuComponent::TextAlign::right:
            return anchorX - textWidth;
        case TitleMenuComponent::TextAlign::left:
        default:
            return anchorX;
        }
    }
}

namespace
{
    [[nodiscard]] std::unique_ptr<Sprite> CreateSafeSprite(ID3D11Device* device, const std::string& path) noexcept
    {
        if (!device) return nullptr;

        // Preventive check: Sprite::Sprite(device, path) asserts if path is non-null but missing on disk.
        // Falling back to nullptr creates a 1x1 white dummy texture so sliders render without crashes.
        if (!path.empty())
        {
            std::error_code ec{};
            if (std::filesystem::is_regular_file(path, ec))
            {
                return std::make_unique<Sprite>(device, path.c_str());
            }
        }
        return std::make_unique<Sprite>(device, nullptr);
    }
}

TitleMenuComponent::TitleMenuComponent()
{
    // Pre-build "0".."100" lookup table once so runtime rendering
    for (std::size_t i{ 0 }; i < m_volumeStrings.size(); ++i)
    {
        char buf[8]{};
        std::snprintf(buf, sizeof(buf), "%zu", i);
        m_volumeStrings[i] = buf;
    }

    ResetSequence(false);
}

void TitleMenuComponent::EnsureResourcesInitialized() noexcept
{
    if (m_isInitialized)
    {
        return;
    }

    auto* const device{ Graphics::Instance().GetDevice() };
    if (!device)
    {
        return;
    }

    m_primitive = std::make_unique<Primitive>(device);

    ReloadFonts();
    ReloadSliderSprites();
    m_isInitialized = true;
}

void TitleMenuComponent::ReloadFonts() noexcept
{
    auto tryLoadFont = [](const std::string& path) noexcept -> std::unique_ptr<FontTTF>
        {
            if (path.empty()) return nullptr;

            std::error_code ec{};
            if (!std::filesystem::is_regular_file(path, ec))
            {
                return nullptr;
            }

            auto font{ std::make_unique<FontTTF>() };
            if (!font->Initialize(path, kSdfBaseFontSize))
            {
                return nullptr;
            }
            return font;
        };

    if (auto loadedDefault{ tryLoadFont(m_config.fontPath) })
    {
        m_defaultFont = std::move(loadedDefault);
    }

    // Rebuild deduplicated cache of section override fonts
    m_fontCache.clear();
    m_fontCache.reserve(7);

    auto cacheOverride = [&](const std::string& path) noexcept
        {
            if (path.empty() || path == m_config.fontPath) return;

            for (const auto& entry : m_fontCache)
            {
                if (entry.path == path) return;
            }

            if (auto loaded{ tryLoadFont(path) })
            {
                m_fontCache.push_back(CachedFontEntry{ path, std::move(loaded) });
            }
        };

    cacheOverride(m_config.pressStartFontPath);
    for (const auto& itemPath : m_config.menuItemFontPaths)
    {
        cacheOverride(itemPath);
    }
    cacheOverride(m_config.optionsHeaderFontPath);
    cacheOverride(m_config.optionsLabelFontPath);
    cacheOverride(m_config.optionsValueFontPath);
}

FontTTF* TitleMenuComponent::ResolveFont(std::string_view overridePath) const noexcept
{
    if (!overridePath.empty())
    {
        for (const auto& entry : m_fontCache)
        {
            if (entry.path == overridePath && entry.font)
            {
                return entry.font.get();
            }
        }
    }
    return m_defaultFont.get();
}

void TitleMenuComponent::ReloadSliderSprites() noexcept
{
    auto* const device{ Graphics::Instance().GetDevice() };
    if (!device)
    {
        return;
    }

    m_sliderTrackSprite = CreateSafeSprite(device, m_config.sliderTrackSpritePath);
    m_sliderFillSprite = CreateSafeSprite(device, m_config.sliderFillSpritePath);
    m_sliderKnobSprite = CreateSafeSprite(device, m_config.sliderKnobSpritePath);
}

void TitleMenuComponent::ResetSequence(bool triggerFadeIn) noexcept
{
    m_phase = Phase::press_start;
    m_selectedItem = MenuItem::start_game;
    m_selectedOption = OptionItem::music;
    m_pulseTimer = 0.0f;
    m_cursorInitialized = false;
    m_hasStartedBgm = false;
    m_requireInputRelease = true;
    m_phaseInputLockTimer = 0.0f;
    m_sliderHoldTimer = 0.0f;
    m_itemColorWeights = { 1.0f, 0.0f, 0.0f };
    m_optionColorWeights = { 1.0f, 0.0f, 0.0f, 0.0f };

    m_pressStartTrack.Reset(CountUtf8Codepoints(m_config.pressStartText));
    for (std::size_t i{ 0 }; i < kMenuCount; ++i)
    {
        m_menuTracks[i].Reset(CountUtf8Codepoints(m_config.menuLabels[i]));
    }

    m_optionsHeaderTrack.Reset(CountUtf8Codepoints(m_config.optionsHeaderText));
    for (std::size_t i{ 0 }; i < kOptionCount; ++i)
    {
        m_optionTracks[i].Reset(CountUtf8Codepoints(m_config.optionLabels[i]));
    }

    if (triggerFadeIn && m_config.fadeInOnPlay)
    {
        ScreenFadeSystem::Instance().StartFadeIn(m_config.fadeInDuration, m_config.fadeColor);
    }
}

void TitleMenuComponent::EnterMainMenu(bool restartTypewriter) noexcept
{
    m_phase = Phase::main_menu;
    m_cursorInitialized = false;
    m_requireInputRelease = true;
    m_phaseInputLockTimer = kPhaseTransitionInputLock;

    if (restartTypewriter)
    {
        m_selectedItem = MenuItem::start_game;
        m_itemColorWeights = { 1.0f, 0.0f, 0.0f };
        for (std::size_t i{ 0 }; i < kMenuCount; ++i)
        {
            m_menuTracks[i].Reset(CountUtf8Codepoints(m_config.menuLabels[i]));
        }
    }
}

void TitleMenuComponent::EnterOptionsMenu() noexcept
{
    m_phase = Phase::options_open;
    m_selectedOption = OptionItem::music;
    m_cursorInitialized = false;
    m_requireInputRelease = true;
    m_phaseInputLockTimer = kPhaseTransitionInputLock;
    m_sliderHoldTimer = 0.0f;
    m_optionColorWeights = { 1.0f, 0.0f, 0.0f, 0.0f };

    // Sync slider values from AudioManager 
    auto& audio{ AudioManager::Instance() };
    m_optionVolumes[0] = std::clamp(static_cast<int>(std::lround(audio.GetGlobalMusicVolume() * 100.0f)), 0, 100);
    m_optionVolumes[1] = std::clamp(static_cast<int>(std::lround(audio.GetGlobalSFXVolume() * 100.0f)), 0, 100);

    // Reset typewriter tracks for inline Options text reveal
    m_optionsHeaderTrack.Reset(CountUtf8Codepoints(m_config.optionsHeaderText));
    for (std::size_t i{ 0 }; i < kOptionCount; ++i)
    {
        m_optionTracks[i].Reset(CountUtf8Codepoints(m_config.optionLabels[i]));
    }
}

void TitleMenuComponent::Update(float dt)
{
    EnsureResourcesInitialized();

    // Freeze runtime input and transitions while in Editor Edit/Pause mode
    if (EditorManager::Instance().GetEditorMode() != EditorMode::Play)
    {
        return;
    }

    if (!m_hasStartedBgm && !m_config.bgmPath.empty())
    {
        AudioManager::Instance().PlayMusic(m_config.bgmPath, m_config.bgmVolume, true);
        m_hasStartedBgm = true;
    }

    if (ScreenFadeSystem::Instance().IsBlockingInput())
    {
        m_requireInputRelease = true;
        return;
    }

    if (m_phaseInputLockTimer > 0.0f)
    {
        m_phaseInputLockTimer = (std::max)(0.0f, m_phaseInputLockTimer - dt);
    }

    if (m_requireInputRelease && !IsAnyTitleInputHeld())
    {
        m_requireInputRelease = false;
    }

    const bool canAcceptInput{ !m_requireInputRelease && m_phaseInputLockTimer <= 0.0f };

    switch (m_phase)
    {
    case Phase::press_start:
    {
        m_pressStartTrack.elapsed += dt;
        const float activeTime{ m_pressStartTrack.elapsed - m_config.typeStartDelay };

        if (activeTime > 0.0f && !m_pressStartTrack.IsComplete())
        {
            const std::size_t prevChars{ m_pressStartTrack.revealedChars };
            const std::size_t targetChars{
                (m_config.typeCharsPerSec > 0.001f)
                    ? static_cast<std::size_t>(activeTime * m_config.typeCharsPerSec)
                    : m_pressStartTrack.totalChars
            };
            m_pressStartTrack.revealedChars = (std::min)(targetChars, m_pressStartTrack.totalChars);

            if (m_pressStartTrack.revealedChars > prevChars && !m_config.typeSfxPath.empty())
            {
                AudioManager::Instance().PlaySFX(m_config.typeSfxPath, m_config.sfxVolume);
            }
        }

        if (m_pressStartTrack.IsComplete())
        {
            m_pulseTimer += dt;
        }

        if (canAcceptInput && IsAnyTitlePromptTriggered())
        {
            if (!m_pressStartTrack.IsComplete())
            {
                // Snap typewriter to 100% and apply brief lockout so rapid spam cannot skip straight into Main Menu
                m_pressStartTrack.revealedChars = m_pressStartTrack.totalChars;
                m_requireInputRelease = true;
                m_phaseInputLockTimer = kPhaseTransitionInputLock;
            }
            else
            {
                if (!m_config.confirmSfxPath.empty())
                {
                    AudioManager::Instance().PlaySFX(m_config.confirmSfxPath, m_config.sfxVolume);
                }
                EnterMainMenu(true);
            }
        }
        break;
    }

    case Phase::main_menu:
    {
        // Advance staggered typewriter reveal for Start Game / Options / Exit
        for (std::size_t i{ 0 }; i < kMenuCount; ++i)
        {
            auto& track{ m_menuTracks[i] };
            track.elapsed += dt;
            if (track.IsComplete()) continue;

            const float itemDelay{ static_cast<float>(i) * m_config.menuStaggerDelay };
            const float activeTime{ track.elapsed - itemDelay };
            if (activeTime <= 0.0f) continue;

            const std::size_t targetChars{
                (m_config.typeCharsPerSec > 0.001f)
                    ? static_cast<std::size_t>(activeTime * m_config.typeCharsPerSec)
                    : track.totalChars
            };
            track.revealedChars = (std::min)(targetChars, track.totalChars);
        }

        // Always sample navigation edges so holding a stick/key during a lockout never fires on release
        const bool upTriggered{ IsUpTriggered() };
        const bool downTriggered{ IsDownTriggered() };

        if (canAcceptInput)
        {
            int currentIndex{ static_cast<int>(m_selectedItem) };
            constexpr int itemCount{ static_cast<int>(kMenuCount) };

            if (upTriggered)
            {
                currentIndex = (currentIndex + itemCount - 1) % itemCount;
                m_selectedItem = static_cast<MenuItem>(currentIndex);
                if (!m_config.moveSfxPath.empty())
                {
                    AudioManager::Instance().PlaySFX(m_config.moveSfxPath, m_config.sfxVolume);
                }
            }
            else if (downTriggered)
            {
                currentIndex = (currentIndex + 1) % itemCount;
                m_selectedItem = static_cast<MenuItem>(currentIndex);
                if (!m_config.moveSfxPath.empty())
                {
                    AudioManager::Instance().PlaySFX(m_config.moveSfxPath, m_config.sfxVolume);
                }
            }
            else if (IsConfirmTriggered(true))
            {
                ExecuteSelectedMenuItem();
            }
        }

        AnimateMenuVisuals(dt);
        break;
    }

    case Phase::options_open:
    {
        // Advance header typewriter track
        m_optionsHeaderTrack.elapsed += dt;
        if (!m_optionsHeaderTrack.IsComplete())
        {
            const std::size_t targetChars{
                (m_config.typeCharsPerSec > 0.001f)
                    ? static_cast<std::size_t>(m_optionsHeaderTrack.elapsed * m_config.typeCharsPerSec)
                    : m_optionsHeaderTrack.totalChars
            };
            m_optionsHeaderTrack.revealedChars = (std::min)(targetChars, m_optionsHeaderTrack.totalChars);
        }

        // Advance staggered typewriter tracks for Music / Sound Effects / Back
        for (std::size_t i{ 0 }; i < kOptionCount; ++i)
        {
            auto& track{ m_optionTracks[i] };
            track.elapsed += dt;
            if (track.IsComplete()) continue;

            const float itemDelay{ static_cast<float>(i + 1) * m_config.menuStaggerDelay };
            const float activeTime{ track.elapsed - itemDelay };
            if (activeTime <= 0.0f) continue;

            const std::size_t targetChars{
                (m_config.typeCharsPerSec > 0.001f)
                    ? static_cast<std::size_t>(activeTime * m_config.typeCharsPerSec)
                    : track.totalChars
            };
            track.revealedChars = (std::min)(targetChars, track.totalChars);
        }

        // Always sample edge states so analog sticks latch cleanly across lockouts
        const bool upTriggered{ IsUpTriggered() };
        const bool downTriggered{ IsDownTriggered() };
        const int  sliderStep{ GetHorizontalSliderStep(dt) };

        if (canAcceptInput)
        {
            if (IsBackTriggered() || (m_selectedOption == OptionItem::back && IsConfirmTriggered(true)))
            {
                if (!m_config.confirmSfxPath.empty())
                {
                    AudioManager::Instance().PlaySFX(m_config.confirmSfxPath, m_config.sfxVolume);
                }
                EnterMainMenu(true);
                return;
            }

            int currentOpt{ static_cast<int>(m_selectedOption) };
            constexpr int optCount{ static_cast<int>(kOptionCount) };

            if (upTriggered)
            {
                currentOpt = (currentOpt + optCount - 1) % optCount;
                m_selectedOption = static_cast<OptionItem>(currentOpt);
                m_sliderHoldTimer = 0.0f;
                if (!m_config.moveSfxPath.empty())
                {
                    AudioManager::Instance().PlaySFX(m_config.moveSfxPath, m_config.sfxVolume);
                }
            }
            else if (downTriggered)
            {
                currentOpt = (currentOpt + 1) % optCount;
                m_selectedOption = static_cast<OptionItem>(currentOpt);
                m_sliderHoldTimer = 0.0f;
                if (!m_config.moveSfxPath.empty())
                {
                    AudioManager::Instance().PlaySFX(m_config.moveSfxPath, m_config.sfxVolume);
                }
            }
            else if (sliderStep != 0 && m_selectedOption == OptionItem::language)
            {
                LocalizationManager::Instance().ToggleLanguage();
                if (!m_config.moveSfxPath.empty())
                {
                    AudioManager::Instance().PlaySFX(m_config.moveSfxPath, m_config.sfxVolume);
                }
            }
            else if (sliderStep != 0 && m_selectedOption != OptionItem::back)
            {
                const std::size_t rowIdx{ static_cast<std::size_t>(m_selectedOption) };
                const int prevVol{ m_optionVolumes[rowIdx] };
                const int nextVol{ std::clamp(prevVol + sliderStep, 0, 100) };

                if (nextVol != prevVol)
                {
                    m_optionVolumes[rowIdx] = nextVol;
                    const float normalized{ static_cast<float>(nextVol) / 100.0f };

                    if (m_selectedOption == OptionItem::music)
                    {
                        AudioManager::Instance().SetGlobalMusicVolume(normalized);
                    }
                    else if (m_selectedOption == OptionItem::sfx)
                    {
                        AudioManager::Instance().SetGlobalSFXVolume(normalized);
                    }
                }
            }
        }

        AnimateOptionsVisuals(dt);
        break;
    }

    case Phase::transitioning:
        break;
    }
}

void TitleMenuComponent::AnimateMenuVisuals(float dt) noexcept
{
    const float targetY{
        m_config.menuAnchorPos.y + static_cast<float>(m_selectedItem) * m_config.menuItemSpacing
    };

    if (!m_cursorInitialized)
    {
        m_visualCursorY = targetY;
        m_cursorInitialized = true;
    }

    const float cursorAlpha{ 1.0f - std::exp(-m_config.cursorSmoothSpeed * dt) };
    m_visualCursorY = Lerp(m_visualCursorY, targetY, cursorAlpha);
    if (std::abs(m_visualCursorY - targetY) < 0.05f)
    {
        m_visualCursorY = targetY;
    }

    const float colorAlpha{ 1.0f - std::exp(-m_config.colorSmoothSpeed * dt) };
    const std::size_t selectedIdx{ static_cast<std::size_t>(m_selectedItem) };
    for (std::size_t i{ 0 }; i < kMenuCount; ++i)
    {
        const float targetWeight{ (i == selectedIdx) ? 1.0f : 0.0f };
        m_itemColorWeights[i] = Lerp(m_itemColorWeights[i], targetWeight, colorAlpha);
        if (std::abs(m_itemColorWeights[i] - targetWeight) < 0.01f)
        {
            m_itemColorWeights[i] = targetWeight;
        }
    }
}

void TitleMenuComponent::AnimateOptionsVisuals(float dt) noexcept
{
    const float targetY{
        m_config.optionsAnchorPos.y + static_cast<float>(m_selectedOption) * m_config.optionsRowSpacing
    };

    if (!m_cursorInitialized)
    {
        m_visualCursorY = targetY;
        m_cursorInitialized = true;
    }

    const float cursorAlpha{ 1.0f - std::exp(-m_config.cursorSmoothSpeed * dt) };
    m_visualCursorY = Lerp(m_visualCursorY, targetY, cursorAlpha);
    if (std::abs(m_visualCursorY - targetY) < 0.05f)
    {
        m_visualCursorY = targetY;
    }

    const float colorAlpha{ 1.0f - std::exp(-m_config.colorSmoothSpeed * dt) };
    const std::size_t selectedIdx{ static_cast<std::size_t>(m_selectedOption) };
    for (std::size_t i{ 0 }; i < kOptionCount; ++i)
    {
        const float targetWeight{ (i == selectedIdx) ? 1.0f : 0.0f };
        m_optionColorWeights[i] = Lerp(m_optionColorWeights[i], targetWeight, colorAlpha);
        if (std::abs(m_optionColorWeights[i] - targetWeight) < 0.01f)
        {
            m_optionColorWeights[i] = targetWeight;
        }
    }
}

void TitleMenuComponent::ExecuteSelectedMenuItem() noexcept
{
    if (!m_config.confirmSfxPath.empty())
    {
        AudioManager::Instance().PlaySFX(m_config.confirmSfxPath, m_config.sfxVolume);
    }

    switch (m_selectedItem)
    {
    case MenuItem::start_game:
        m_phase = Phase::transitioning;
        AudioManager::Instance().FadeOutMusic(m_config.fadeOutDuration);
        ScreenFadeSystem::Instance().TransitionToScene(
            m_config.fadeOutDuration,
            m_config.fadeInDuration,
            m_config.fadeColor,
            []() { return std::make_unique<SceneLoading>(); }
        );
        break;

    case MenuItem::options:
        EnterOptionsMenu();
        break;

    case MenuItem::exit_game:
        m_phase = Phase::transitioning;
        AudioManager::Instance().FadeOutMusic(m_config.fadeOutDuration);
        ScreenFadeSystem::Instance().FadeOutAndExecute(
            m_config.fadeOutDuration,
            m_config.fadeColor,
            []()
            {
                if (auto* const fw{ Framework::Instance() })
                {
                    fw->Quit();
                }
            }
        );
        break;

    default:
        break;
    }
}

void TitleMenuComponent::RenderUI(ID3D11DeviceContext* dc, float screenW, float screenH)
{
    EnsureResourcesInitialized();
    if (!dc || !m_defaultFont)
    {
        return;
    }

    const bool isEditPreview{ EditorManager::Instance().GetEditorMode() != EditorMode::Play };
    const Phase activePhase{ isEditPreview ? m_editPreviewPhase : m_phase };

    const float scaleX{ screenW / UI::s_baseWidth };
    const float scaleY{ screenH / UI::s_baseHeight };
    const float uniformScale{ (std::min)(scaleX, scaleY) };

    // Flush background/logo UIImageComponents up to m_config.sortOrder before drawing immediate text/sprites.
    Engine::Graphics::UI2DBatcher::Instance().FlushUpTo(dc, screenW, screenH, m_config.sortOrder);

    auto* const rs{ Graphics::Instance().GetRenderState() };
    dc->OMSetDepthStencilState(rs->GetDepthStencilState(DepthState::NoTestNoWrite), 0);

    switch (activePhase)
    {
    case Phase::press_start:
    {
        const std::string_view visibleText{
            isEditPreview
                ? std::string_view{ m_config.pressStartText }
                : Utf8PrefixView(m_config.pressStartText, m_pressStartTrack.revealedChars)
        };
        if (visibleText.empty()) return;

        FontTTF* const promptFont{ ResolveFont(m_config.pressStartFontPath) };
        const float promptBasePx{ (std::max)(1.0f, promptFont->GetBaseFontSize()) };
        const float clampedPx{ (std::max)(8.0f, m_config.pressStartFontSize) };
        const float textScale{ (clampedPx / promptBasePx) * uniformScale };
        const DirectX::XMFLOAT2 fullBounds{ promptFont->MeasureText(m_config.pressStartText, textScale) };

        const float drawX{ ComputeAlignedX(m_config.pressStartPos.x * scaleX, fullBounds.x, m_config.pressStartAlign) };
        const float drawY{ m_config.pressStartPos.y * scaleY };

        float alpha{ m_config.pressStartColor.w };
        if (!isEditPreview && m_pressStartTrack.IsComplete())
        {
            const float pulseWave{ 0.5f + 0.5f * std::sin(m_pulseTimer * m_config.pulseSpeed) };
            alpha *= Lerp(m_config.pulseMinAlpha, 1.0f, pulseWave);
        }

        promptFont->Draw(
            visibleText,
            drawX, drawY,
            textScale,
            { m_config.pressStartColor.x, m_config.pressStartColor.y, m_config.pressStartColor.z, alpha }
        );
        break;
    }

    case Phase::main_menu:
    case Phase::transitioning:
    {
        float selectedLeftEdgeX{ m_config.menuAnchorPos.x * scaleX };
        float selectedItemScale{ uniformScale };
        float selectedItemBasePx{ kSdfBaseFontSize };

        for (std::size_t i{ 0 }; i < kMenuCount; ++i)
        {
            const std::string_view fullLabel{ m_config.menuLabels[i] };
            const std::string_view visibleLabel{
                isEditPreview
                    ? fullLabel
                    : Utf8PrefixView(fullLabel, m_menuTracks[i].revealedChars)
            };

            FontTTF* const itemFont{ ResolveFont(m_config.menuItemFontPaths[i]) };
            const float itemBasePx{ (std::max)(1.0f, itemFont->GetBaseFontSize()) };
            const float itemPx{ (std::max)(8.0f, m_config.menuItemFontSizes[i]) };
            const float textScale{ (itemPx / itemBasePx) * uniformScale };
            const DirectX::XMFLOAT2 bounds{ itemFont->MeasureText(fullLabel, textScale) };

            const float drawX{ ComputeAlignedX(m_config.menuAnchorPos.x * scaleX, bounds.x, m_config.menuAlign) };
            const float drawY{ (m_config.menuAnchorPos.y + static_cast<float>(i) * m_config.menuItemSpacing) * scaleY };

            if (i == static_cast<std::size_t>(m_selectedItem))
            {
                selectedLeftEdgeX = drawX;
                selectedItemScale = textScale;
                selectedItemBasePx = itemBasePx;
            }

            if (visibleLabel.empty()) continue;

            const float w{ isEditPreview ? ((i == static_cast<std::size_t>(m_selectedItem)) ? 1.0f : 0.0f) : m_itemColorWeights[i] };
            const DirectX::XMFLOAT4 color{
                Lerp(m_config.normalColor.x, m_config.selectedColor.x, w),
                Lerp(m_config.normalColor.y, m_config.selectedColor.y, w),
                Lerp(m_config.normalColor.z, m_config.selectedColor.z, w),
                Lerp(m_config.normalColor.w, m_config.selectedColor.w, w)
            };

            itemFont->Draw(visibleLabel, drawX, drawY, textScale, color);
        }

        if (m_config.showCursor && m_primitive)
        {
            const float cursorYBase{
                isEditPreview
                    ? (m_config.menuAnchorPos.y + static_cast<float>(m_selectedItem) * m_config.menuItemSpacing)
                    : m_visualCursorY
            };

            const float halfH{ m_config.cursorSize * 0.5f * uniformScale };
            const float width{ m_config.cursorSize * uniformScale };
            const float tipX{ selectedLeftEdgeX - (m_config.cursorOffsetX * scaleX) };
            const float centerY{ (cursorYBase * scaleY) - (selectedItemBasePx * 0.30f * selectedItemScale) };

            dc->OMSetBlendState(rs->GetBlendState(BlendState::Transparency), nullptr, 0xFFFFFFFF);
            m_primitive->Triangle(
                tipX - width, centerY - halfH,
                tipX, centerY,
                tipX - width, centerY + halfH,
                m_config.selectedColor.x, m_config.selectedColor.y, m_config.selectedColor.z, m_config.selectedColor.w
            );
            m_primitive->Render(dc);
        }
        break;
    }

    case Phase::options_open:
    {
        // Primitive Divider Line 
        if (m_config.showOptionsDivider && m_primitive)
        {
            const float divX{ (m_config.optionsAnchorPos.x + m_config.optionsDividerOffset.x) * scaleX };
            const float divY{ (m_config.optionsHeaderPos.y + m_config.optionsDividerOffset.y) * scaleY };
            const float divW{ m_config.optionsDividerSize.x * scaleX };
            const float divH{ m_config.optionsDividerSize.y * scaleY };

            dc->OMSetBlendState(rs->GetBlendState(BlendState::Transparency), nullptr, 0xFFFFFFFF);
            m_primitive->Rect(
                divX, divY, divW, divH,
                0.0f, 0.0f, 0.0f,
                m_config.optionsDividerColor.x,
                m_config.optionsDividerColor.y,
                m_config.optionsDividerColor.z,
                m_config.optionsDividerColor.w
            );
            m_primitive->Render(dc);
        }

        // Options Header Typewriter Text
        const std::string_view visibleHeader{
            isEditPreview
                ? std::string_view{ m_config.optionsHeaderText }
                : Utf8PrefixView(m_config.optionsHeaderText, m_optionsHeaderTrack.revealedChars)
        };
        if (!visibleHeader.empty())
        {
            FontTTF* const headerFont{ ResolveFont(m_config.optionsHeaderFontPath) };
            const float headerBasePx{ (std::max)(1.0f, headerFont->GetBaseFontSize()) };
            const float headerPx{ (std::max)(8.0f, m_config.optionsHeaderFontSize) };
            const float headerScale{ (headerPx / headerBasePx) * uniformScale };
            const DirectX::XMFLOAT2 headerBounds{ headerFont->MeasureText(m_config.optionsHeaderText, headerScale) };
            const float headerX{ ComputeAlignedX(m_config.optionsHeaderPos.x * scaleX, headerBounds.x, m_config.optionsHeaderAlign) };
            const float headerY{ m_config.optionsHeaderPos.y * scaleY };

            headerFont->Draw(visibleHeader, headerX, headerY, headerScale, m_config.optionsHeaderColor);
        }

        // Option Rows (Music / Sound Effects / Back) Typewriter Text + Numeric Value
        FontTTF* const labelFont{ ResolveFont(m_config.optionsLabelFontPath) };
        const float labelBasePx{ (std::max)(1.0f, labelFont->GetBaseFontSize()) };
        const float itemPx{ (std::max)(8.0f, m_config.optionsItemFontSize) };
        const float labelScale{ (itemPx / labelBasePx) * uniformScale };

        FontTTF* const valueFont{ ResolveFont(m_config.optionsValueFontPath) };
        const float valueBasePx{ (std::max)(1.0f, valueFont->GetBaseFontSize()) };
        const float valuePx{ (std::max)(8.0f, m_config.optionsValueFontSize) };
        const float valueScale{ (valuePx / valueBasePx) * uniformScale };

        float selectedLeftEdgeX{ m_config.optionsAnchorPos.x * scaleX };
        const std::size_t selectedIdx{ static_cast<std::size_t>(m_selectedOption) };

        for (std::size_t i{ 0 }; i < kOptionCount; ++i)
        {
            const std::string_view fullLabel{ m_config.optionLabels[i] };
            const std::string_view visibleLabel{
                isEditPreview
                    ? fullLabel
                    : Utf8PrefixView(fullLabel, m_optionTracks[i].revealedChars)
            };

            const DirectX::XMFLOAT2 bounds{ labelFont->MeasureText(fullLabel, labelScale) };
            const float drawX{ ComputeAlignedX(m_config.optionsAnchorPos.x * scaleX, bounds.x, m_config.optionsLabelAlign) };
            const float drawY{ (m_config.optionsAnchorPos.y + static_cast<float>(i) * m_config.optionsRowSpacing) * scaleY };

            if (i == selectedIdx)
            {
                selectedLeftEdgeX = drawX;
            }

            const float w{ isEditPreview ? ((i == selectedIdx) ? 1.0f : 0.0f) : m_optionColorWeights[i] };
            const DirectX::XMFLOAT4 textColor{
                Lerp(m_config.normalColor.x, m_config.selectedColor.x, w),
                Lerp(m_config.normalColor.y, m_config.selectedColor.y, w),
                Lerp(m_config.normalColor.z, m_config.selectedColor.z, w),
                Lerp(m_config.normalColor.w, m_config.selectedColor.w, w)
            };

            if (!visibleLabel.empty())
            {
                labelFont->Draw(visibleLabel, drawX, drawY, labelScale, textColor);
            }

            // Render volume percentage or Language selector with its dedicated font & size once row typewriter finishes
            if (i < kSliderRowCount && (isEditPreview || m_optionTracks[i].IsComplete()))
            {
                const int vol{ std::clamp(m_optionVolumes[i], 0, 100) };
                const float valueX{
                    (m_config.optionsAnchorPos.x + m_config.sliderOffsetX + m_config.sliderWidth + m_config.sliderValueGapX) * scaleX
                };
                valueFont->Draw(m_volumeStrings[static_cast<std::size_t>(vol)], valueX, drawY, valueScale, textColor);
            }
            else if (i == static_cast<std::size_t>(OptionItem::language) && (isEditPreview || m_optionTracks[i].IsComplete()))
            {
                const std::string_view langLabel{
                    LocalizationManager::GetOptionDisplayLabel(LocalizationManager::Instance().GetLanguage())
                };
                const float langX{ (m_config.optionsAnchorPos.x + m_config.sliderOffsetX) * scaleX };
                valueFont->Draw(langLabel, langX, drawY, valueScale, textColor);
            }
        }

        // Slider Sprites (Track, Fill, Knob)
        for (std::size_t i{ 0 }; i < kSliderRowCount; ++i)
        {
            const float rowBaseY{ m_config.optionsAnchorPos.y + static_cast<float>(i) * m_config.optionsRowSpacing };
            const float trackX{ (m_config.optionsAnchorPos.x + m_config.sliderOffsetX) * scaleX };
            const float trackY{ (rowBaseY + m_config.sliderOffsetY - (m_config.sliderHeight * 0.5f)) * scaleY };
            const float trackW{ m_config.sliderWidth * scaleX };
            const float trackH{ m_config.sliderHeight * scaleY };

            const float percent{ static_cast<float>(std::clamp(m_optionVolumes[i], 0, 100)) / 100.0f };

            if (m_sliderTrackSprite)
            {
                m_sliderTrackSprite->Render(
                    dc, trackX, trackY, 0.0f, trackW, trackH, 0.0f,
                    m_config.sliderTrackColor.x, m_config.sliderTrackColor.y,
                    m_config.sliderTrackColor.z, m_config.sliderTrackColor.w
                );
            }

            if (m_sliderFillSprite && percent > 0.001f)
            {
                m_sliderFillSprite->Render(
                    dc, trackX, trackY, 0.0f, trackW * percent, trackH, 0.0f,
                    m_config.sliderFillColor.x, m_config.sliderFillColor.y,
                    m_config.sliderFillColor.z, m_config.sliderFillColor.w
                );
            }

            if (m_sliderKnobSprite)
            {
                const float knobW{ m_config.knobWidth * scaleX };
                const float knobH{ m_config.knobHeight * scaleY };
                const float usableTrackW{ (std::max)(0.0f, trackW - knobW) };
                const float knobX{ trackX + (percent * usableTrackW) };
                const float knobY{ (rowBaseY + m_config.sliderOffsetY - (m_config.knobHeight * 0.5f)) * scaleY };

                const float w{ isEditPreview ? ((i == selectedIdx) ? 1.0f : 0.0f) : m_optionColorWeights[i] };
                const DirectX::XMFLOAT4 knobColor{
                    Lerp(m_config.sliderKnobNormalColor.x, m_config.sliderKnobSelectedColor.x, w),
                    Lerp(m_config.sliderKnobNormalColor.y, m_config.sliderKnobSelectedColor.y, w),
                    Lerp(m_config.sliderKnobNormalColor.z, m_config.sliderKnobSelectedColor.z, w),
                    Lerp(m_config.sliderKnobNormalColor.w, m_config.sliderKnobSelectedColor.w, w)
                };

                m_sliderKnobSprite->Render(
                    dc, knobX, knobY, 0.0f, knobW, knobH, 0.0f,
                    knobColor.x, knobColor.y, knobColor.z, knobColor.w
                );
            }
        }

        // Selection Cursor Triangle
        if (m_config.showCursor && m_primitive)
        {
            const float cursorYBase{
                isEditPreview
                    ? (m_config.optionsAnchorPos.y + static_cast<float>(m_selectedOption) * m_config.optionsRowSpacing)
                    : m_visualCursorY
            };

            const float halfH{ m_config.cursorSize * 0.5f * uniformScale };
            const float width{ m_config.cursorSize * uniformScale };
            const float tipX{ selectedLeftEdgeX - (m_config.cursorOffsetX * scaleX) };
            const float centerY{ (cursorYBase * scaleY) - (labelBasePx * 0.30f * labelScale) };

            dc->OMSetBlendState(rs->GetBlendState(BlendState::Transparency), nullptr, 0xFFFFFFFF);
            m_primitive->Triangle(
                tipX - width, centerY - halfH,
                tipX, centerY,
                tipX - width, centerY + halfH,
                m_config.selectedColor.x, m_config.selectedColor.y, m_config.selectedColor.z, m_config.selectedColor.w
            );
            m_primitive->Render(dc);
        }
        break;
    }
    }
}

void TitleMenuComponent::DrawInspector()
{
    ImGui::TextDisabled("EDITOR PREVIEW");
    const char* const previewNames[]{ "Title Prompt (Press Any Button)", "Main Menu", "Options (Typewriter + Sliders)" };
    int previewIdx{ static_cast<int>(m_editPreviewPhase) };
    if (previewIdx > 2) previewIdx = 1;
    if (ImGui::Combo("Preview Phase", &previewIdx, previewNames, IM_ARRAYSIZE(previewNames)))
    {
        m_editPreviewPhase = static_cast<Phase>(previewIdx);
    }

    if (ImGui::Button("Replay Sequence"))
    {
        ResetSequence(true);
    }

    static constexpr const char* kAlignNames[]{ "Left", "Center", "Right" };
    ImGui::DragInt("Sort Order (Z-Layer)", &m_config.sortOrder, 1.0f, -1000, 1000);

    ImGui::Separator();
    ImGui::TextDisabled("DEFAULT FONT (FALLBACK SDF)");
    bool anyFontChanged{ InputFontWithBrowse("Default Font", m_config.fontPath) };
    if (ImGui::Button("Reload All Fonts"))
    {
        anyFontChanged = true;
    }

    ImGui::Separator();
    ImGui::TextDisabled("SCREEN FADE");
    ImGui::Checkbox("Fade In On Play", &m_config.fadeInOnPlay);
    ImGui::DragFloat("Fade In Duration (s)", &m_config.fadeInDuration, 0.05f, 0.0f, 10.0f);
    ImGui::DragFloat("Fade Out Duration (s)", &m_config.fadeOutDuration, 0.05f, 0.0f, 10.0f);
    ImGui::ColorEdit4("Fade Color", &m_config.fadeColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("TITLE PROMPT (TYPEWRITER)");
    if (InputStdString("Prompt Text", m_config.pressStartText))
    {
        m_pressStartTrack.Reset(CountUtf8Codepoints(m_config.pressStartText));
    }
    anyFontChanged |= InputFontWithBrowse("Prompt Font", m_config.pressStartFontPath);
    ImGui::DragFloat2("Prompt Pos (1920x1080)", &m_config.pressStartPos.x, 1.0f);
    ImGui::DragFloat("Prompt Size (px)", &m_config.pressStartFontSize, 0.5f, 8.0f, 256.0f, "%.1f px");
    {
        int alignIdx{ static_cast<int>(m_config.pressStartAlign) };
        if (ImGui::Combo("Prompt Align", &alignIdx, kAlignNames, IM_ARRAYSIZE(kAlignNames)))
        {
            m_config.pressStartAlign = static_cast<TextAlign>(alignIdx);
        }
    }
    ImGui::DragFloat("Type Speed (chars/s)", &m_config.typeCharsPerSec, 0.5f, 0.0f, 120.0f);
    ImGui::DragFloat("Type Start Delay (s)", &m_config.typeStartDelay, 0.05f, 0.0f, 5.0f);
    ImGui::DragFloat("Pulse Speed", &m_config.pulseSpeed, 0.1f, 0.0f, 15.0f);
    ImGui::SliderFloat("Pulse Min Alpha", &m_config.pulseMinAlpha, 0.0f, 1.0f);
    ImGui::ColorEdit4("Prompt Color", &m_config.pressStartColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("MAIN MENU (PER-ITEM FONTS)");
    InputStdString("Label: Start Game", m_config.menuLabels[0]);
    anyFontChanged |= InputFontWithBrowse("Font: Start Game", m_config.menuItemFontPaths[0]);
    ImGui::DragFloat("Size: Start Game (px)", &m_config.menuItemFontSizes[0], 0.5f, 8.0f, 256.0f, "%.1f px");

    InputStdString("Label: Options", m_config.menuLabels[1]);
    anyFontChanged |= InputFontWithBrowse("Font: Options", m_config.menuItemFontPaths[1]);
    ImGui::DragFloat("Size: Options (px)", &m_config.menuItemFontSizes[1], 0.5f, 8.0f, 256.0f, "%.1f px");

    InputStdString("Label: Exit", m_config.menuLabels[2]);
    anyFontChanged |= InputFontWithBrowse("Font: Exit", m_config.menuItemFontPaths[2]);
    ImGui::DragFloat("Size: Exit (px)", &m_config.menuItemFontSizes[2], 0.5f, 8.0f, 256.0f, "%.1f px");

    ImGui::DragFloat2("Menu Anchor (1920x1080)", &m_config.menuAnchorPos.x, 1.0f);
    {
        int alignIdx{ static_cast<int>(m_config.menuAlign) };
        if (ImGui::Combo("Menu Align", &alignIdx, kAlignNames, IM_ARRAYSIZE(kAlignNames)))
        {
            m_config.menuAlign = static_cast<TextAlign>(alignIdx);
        }
    }
    ImGui::DragFloat("Item Spacing", &m_config.menuItemSpacing, 1.0f, 16.0f, 200.0f);
    ImGui::DragFloat("Item Type Stagger (s)", &m_config.menuStaggerDelay, 0.02f, 0.0f, 2.0f);
    ImGui::ColorEdit4("Normal Color", &m_config.normalColor.x);
    ImGui::ColorEdit4("Selected Color", &m_config.selectedColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("OPTIONS (TYPEWRITER + SLIDER SPRITES)");
    if (InputStdString("Options Header", m_config.optionsHeaderText))
    {
        m_optionsHeaderTrack.Reset(CountUtf8Codepoints(m_config.optionsHeaderText));
    }
    anyFontChanged |= InputFontWithBrowse("Options Header Font", m_config.optionsHeaderFontPath);
    ImGui::DragFloat2("Options Header Pos", &m_config.optionsHeaderPos.x, 1.0f);
    ImGui::DragFloat("Options Header Size (px)", &m_config.optionsHeaderFontSize, 0.5f, 8.0f, 256.0f, "%.1f px");
    {
        int alignIdx{ static_cast<int>(m_config.optionsHeaderAlign) };
        if (ImGui::Combo("Options Header Align", &alignIdx, kAlignNames, IM_ARRAYSIZE(kAlignNames)))
        {
            m_config.optionsHeaderAlign = static_cast<TextAlign>(alignIdx);
        }
    }
    ImGui::ColorEdit4("Options Header Color", &m_config.optionsHeaderColor.x);

    if (InputStdString("Option Label: Music", m_config.optionLabels[0]))
    {
        m_optionTracks[0].Reset(CountUtf8Codepoints(m_config.optionLabels[0]));
    }
    if (InputStdString("Option Label: SFX", m_config.optionLabels[1]))
    {
        m_optionTracks[1].Reset(CountUtf8Codepoints(m_config.optionLabels[1]));
    }
    if (InputStdString("Option Label: Language", m_config.optionLabels[2]))
    {
        m_optionTracks[2].Reset(CountUtf8Codepoints(m_config.optionLabels[2]));
    }
    if (InputStdString("Option Label: Back", m_config.optionLabels[3]))
    {
        m_optionTracks[3].Reset(CountUtf8Codepoints(m_config.optionLabels[3]));
    }
    anyFontChanged |= InputFontWithBrowse("Options Labels Font", m_config.optionsLabelFontPath);
    anyFontChanged |= InputFontWithBrowse("Audio Numbers Font", m_config.optionsValueFontPath);
    ImGui::DragFloat2("Options Anchor (1920x1080)", &m_config.optionsAnchorPos.x, 1.0f);
    ImGui::DragFloat("Options Label Size (px)", &m_config.optionsItemFontSize, 0.5f, 8.0f, 256.0f, "%.1f px");
    ImGui::DragFloat("Audio Numbers Size (px)", &m_config.optionsValueFontSize, 0.5f, 8.0f, 256.0f, "%.1f px");
    {
        int alignIdx{ static_cast<int>(m_config.optionsLabelAlign) };
        if (ImGui::Combo("Options Label Align", &alignIdx, kAlignNames, IM_ARRAYSIZE(kAlignNames)))
        {
            m_config.optionsLabelAlign = static_cast<TextAlign>(alignIdx);
        }
    }
    ImGui::DragFloat("Options Row Spacing", &m_config.optionsRowSpacing, 1.0f, 20.0f, 200.0f);

    if (anyFontChanged)
    {
        ReloadFonts();
    }

    bool sliderSpriteChanged{ false };
    sliderSpriteChanged |= InputStdString("Slider Track Sprite", m_config.sliderTrackSpritePath);
    sliderSpriteChanged |= InputStdString("Slider Fill Sprite", m_config.sliderFillSpritePath);
    sliderSpriteChanged |= InputStdString("Slider Knob Sprite", m_config.sliderKnobSpritePath);
    if (sliderSpriteChanged || ImGui::Button("Reload Slider Sprites"))
    {
        ReloadSliderSprites();
    }
    ImGui::DragFloat("Slider Offset X", &m_config.sliderOffsetX, 1.0f, -800.0f, 1200.0f);
    ImGui::DragFloat("Slider Offset Y", &m_config.sliderOffsetY, 0.5f, -200.0f, 200.0f);
    ImGui::DragFloat("Slider Width", &m_config.sliderWidth, 1.0f, 20.0f, 1000.0f);
    ImGui::DragFloat("Slider Height", &m_config.sliderHeight, 0.5f, 1.0f, 128.0f);
    ImGui::DragFloat("Knob Width", &m_config.knobWidth, 0.5f, 1.0f, 128.0f);
    ImGui::DragFloat("Knob Height", &m_config.knobHeight, 0.5f, 1.0f, 128.0f);
    ImGui::DragFloat("Value Gap X", &m_config.sliderValueGapX, 1.0f, 0.0f, 300.0f);
    ImGui::ColorEdit4("Slider Track Color", &m_config.sliderTrackColor.x);
    ImGui::ColorEdit4("Slider Fill Color", &m_config.sliderFillColor.x);
    ImGui::ColorEdit4("Knob Normal Color", &m_config.sliderKnobNormalColor.x);
    ImGui::ColorEdit4("Knob Selected Color", &m_config.sliderKnobSelectedColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("PRIMITIVE UI ACCENTS");
    ImGui::Checkbox("Show Options Divider", &m_config.showOptionsDivider);
    ImGui::DragFloat2("Divider Offset", &m_config.optionsDividerOffset.x, 1.0f);
    ImGui::DragFloat2("Divider Size (W, H)", &m_config.optionsDividerSize.x, 1.0f, 1.0f, 1920.0f);
    ImGui::ColorEdit4("Divider Color", &m_config.optionsDividerColor.x);

    ImGui::Separator();
    ImGui::TextDisabled("CURSOR");
    ImGui::Checkbox("Show Cursor", &m_config.showCursor);
    ImGui::DragFloat("Cursor Offset X", &m_config.cursorOffsetX, 1.0f, 0.0f, 200.0f);
    ImGui::DragFloat("Cursor Size", &m_config.cursorSize, 0.5f, 4.0f, 64.0f);
    ImGui::DragFloat("Cursor Smooth Speed", &m_config.cursorSmoothSpeed, 0.5f, 1.0f, 40.0f);

    ImGui::Separator();
    ImGui::TextDisabled("AUDIO (OPTIONAL)");
    InputStdString("BGM Path (.wav)", m_config.bgmPath);
    ImGui::SliderFloat("BGM Volume", &m_config.bgmVolume, 0.0f, 1.0f);
    InputStdString("Type SFX Path", m_config.typeSfxPath);
    InputStdString("Move SFX Path", m_config.moveSfxPath);
    InputStdString("Confirm SFX Path", m_config.confirmSfxPath);
    ImGui::SliderFloat("SFX Volume", &m_config.sfxVolume, 0.0f, 1.0f);
}

void TitleMenuComponent::Serialize(nlohmann::json& outJson) const
{
    outJson["SortOrder"] = m_config.sortOrder;
    outJson["FontPath"] = m_config.fontPath;

    outJson["FadeInOnPlay"] = m_config.fadeInOnPlay;
    outJson["FadeInDuration"] = m_config.fadeInDuration;
    outJson["FadeOutDuration"] = m_config.fadeOutDuration;
    outJson["FadeColor"] = { m_config.fadeColor.x, m_config.fadeColor.y, m_config.fadeColor.z, m_config.fadeColor.w };

    outJson["PressStartText"] = m_config.pressStartText;
    outJson["PressStartFontPath"] = m_config.pressStartFontPath;
    outJson["PressStartPos"] = { m_config.pressStartPos.x, m_config.pressStartPos.y };
    outJson["PressStartFontSize"] = m_config.pressStartFontSize;
    outJson["PressStartAlign"] = static_cast<int>(m_config.pressStartAlign);
    outJson["TypeCharsPerSec"] = m_config.typeCharsPerSec;
    outJson["TypeStartDelay"] = m_config.typeStartDelay;
    outJson["PulseSpeed"] = m_config.pulseSpeed;
    outJson["PulseMinAlpha"] = m_config.pulseMinAlpha;
    outJson["PressStartColor"] = {
        m_config.pressStartColor.x, m_config.pressStartColor.y,
        m_config.pressStartColor.z, m_config.pressStartColor.w
    };

    outJson["MenuLabels"] = { m_config.menuLabels[0], m_config.menuLabels[1], m_config.menuLabels[2] };
    outJson["MenuItemFontPaths"] = { m_config.menuItemFontPaths[0], m_config.menuItemFontPaths[1], m_config.menuItemFontPaths[2] };
    outJson["MenuItemFontSizes"] = { m_config.menuItemFontSizes[0], m_config.menuItemFontSizes[1], m_config.menuItemFontSizes[2] };
    outJson["MenuAnchorPos"] = { m_config.menuAnchorPos.x, m_config.menuAnchorPos.y };
    outJson["MenuAlign"] = static_cast<int>(m_config.menuAlign);
    outJson["MenuItemSpacing"] = m_config.menuItemSpacing;
    outJson["MenuStaggerDelay"] = m_config.menuStaggerDelay;
    outJson["NormalColor"] = { m_config.normalColor.x, m_config.normalColor.y, m_config.normalColor.z, m_config.normalColor.w };
    outJson["SelectedColor"] = { m_config.selectedColor.x, m_config.selectedColor.y, m_config.selectedColor.z, m_config.selectedColor.w };

    outJson["OptionsHeaderText"] = m_config.optionsHeaderText;
    outJson["OptionsHeaderFontPath"] = m_config.optionsHeaderFontPath;
    outJson["OptionsHeaderPos"] = { m_config.optionsHeaderPos.x, m_config.optionsHeaderPos.y };
    outJson["OptionsHeaderFontSize"] = m_config.optionsHeaderFontSize;
    outJson["OptionsHeaderAlign"] = static_cast<int>(m_config.optionsHeaderAlign);
    outJson["OptionsHeaderColor"] = {
        m_config.optionsHeaderColor.x, m_config.optionsHeaderColor.y,
        m_config.optionsHeaderColor.z, m_config.optionsHeaderColor.w
    };
    outJson["OptionLabels"] = { m_config.optionLabels[0], m_config.optionLabels[1], m_config.optionLabels[2], m_config.optionLabels[3] };
    outJson["OptionsLabelFontPath"] = m_config.optionsLabelFontPath;
    outJson["OptionsValueFontPath"] = m_config.optionsValueFontPath;
    outJson["OptionsAnchorPos"] = { m_config.optionsAnchorPos.x, m_config.optionsAnchorPos.y };
    outJson["OptionsItemFontSize"] = m_config.optionsItemFontSize;
    outJson["OptionsValueFontSize"] = m_config.optionsValueFontSize;
    outJson["OptionsLabelAlign"] = static_cast<int>(m_config.optionsLabelAlign);
    outJson["OptionsRowSpacing"] = m_config.optionsRowSpacing;

    outJson["SliderTrackSpritePath"] = m_config.sliderTrackSpritePath;
    outJson["SliderFillSpritePath"] = m_config.sliderFillSpritePath;
    outJson["SliderKnobSpritePath"] = m_config.sliderKnobSpritePath;
    outJson["SliderOffsetX"] = m_config.sliderOffsetX;
    outJson["SliderOffsetY"] = m_config.sliderOffsetY;
    outJson["SliderWidth"] = m_config.sliderWidth;
    outJson["SliderHeight"] = m_config.sliderHeight;
    outJson["KnobWidth"] = m_config.knobWidth;
    outJson["KnobHeight"] = m_config.knobHeight;
    outJson["SliderValueGapX"] = m_config.sliderValueGapX;
    outJson["SliderTrackColor"] = {
        m_config.sliderTrackColor.x, m_config.sliderTrackColor.y,
        m_config.sliderTrackColor.z, m_config.sliderTrackColor.w
    };
    outJson["SliderFillColor"] = {
        m_config.sliderFillColor.x, m_config.sliderFillColor.y,
        m_config.sliderFillColor.z, m_config.sliderFillColor.w
    };
    outJson["SliderKnobNormalColor"] = {
        m_config.sliderKnobNormalColor.x, m_config.sliderKnobNormalColor.y,
        m_config.sliderKnobNormalColor.z, m_config.sliderKnobNormalColor.w
    };
    outJson["SliderKnobSelectedColor"] = {
        m_config.sliderKnobSelectedColor.x, m_config.sliderKnobSelectedColor.y,
        m_config.sliderKnobSelectedColor.z, m_config.sliderKnobSelectedColor.w
    };

    outJson["ShowOptionsDivider"] = m_config.showOptionsDivider;
    outJson["OptionsDividerOffset"] = { m_config.optionsDividerOffset.x, m_config.optionsDividerOffset.y };
    outJson["OptionsDividerSize"] = { m_config.optionsDividerSize.x, m_config.optionsDividerSize.y };
    outJson["OptionsDividerColor"] = {
        m_config.optionsDividerColor.x, m_config.optionsDividerColor.y,
        m_config.optionsDividerColor.z, m_config.optionsDividerColor.w
    };

    outJson["ShowCursor"] = m_config.showCursor;
    outJson["CursorOffsetX"] = m_config.cursorOffsetX;
    outJson["CursorSize"] = m_config.cursorSize;
    outJson["CursorSmoothSpeed"] = m_config.cursorSmoothSpeed;
    outJson["ColorSmoothSpeed"] = m_config.colorSmoothSpeed;

    outJson["BgmPath"] = m_config.bgmPath;
    outJson["BgmVolume"] = m_config.bgmVolume;
    outJson["TypeSfxPath"] = m_config.typeSfxPath;
    outJson["MoveSfxPath"] = m_config.moveSfxPath;
    outJson["ConfirmSfxPath"] = m_config.confirmSfxPath;
    outJson["SfxVolume"] = m_config.sfxVolume;
}

void TitleMenuComponent::Deserialize(const nlohmann::json& inJson)
{
    auto readFloat2 = [&](const char* key, DirectX::XMFLOAT2& out)
        {
            if (inJson.contains(key) && inJson[key].is_array() && inJson[key].size() == 2)
            {
                out.x = inJson[key][0];
                out.y = inJson[key][1];
            }
        };

    auto readFloat4 = [&](const char* key, DirectX::XMFLOAT4& out)
        {
            if (inJson.contains(key) && inJson[key].is_array() && inJson[key].size() == 4)
            {
                out.x = inJson[key][0];
                out.y = inJson[key][1];
                out.z = inJson[key][2];
                out.w = inJson[key][3];
            }
        };

    auto readAlign = [&](const char* key, TextAlign fallback) -> TextAlign
        {
            const int raw{ std::clamp(inJson.value(key, static_cast<int>(fallback)), 0, 2) };
            return static_cast<TextAlign>(raw);
        };

    m_config.sortOrder = inJson.value("SortOrder", m_config.sortOrder);
    m_config.fontPath = inJson.value("FontPath", m_config.fontPath);

    // Backwards compatibility
    const float legacyFontSize{ inJson.value("FontSize", 42.0f) };
    const TextAlign legacyAlign{ inJson.value("CenterText", true) ? TextAlign::center : TextAlign::left };

    m_config.fadeInOnPlay = inJson.value("FadeInOnPlay", m_config.fadeInOnPlay);
    m_config.fadeInDuration = inJson.value("FadeInDuration", m_config.fadeInDuration);
    m_config.fadeOutDuration = inJson.value("FadeOutDuration", m_config.fadeOutDuration);
    readFloat4("FadeColor", m_config.fadeColor);

    m_config.pressStartText = inJson.value("PressStartText", m_config.pressStartText);
    m_config.pressStartFontPath = inJson.value("PressStartFontPath", m_config.pressStartFontPath);
    readFloat2("PressStartPos", m_config.pressStartPos);
    if (inJson.contains("PressStartFontSize"))
    {
        m_config.pressStartFontSize = inJson.value("PressStartFontSize", m_config.pressStartFontSize);
    }
    else
    {
        m_config.pressStartFontSize = legacyFontSize * inJson.value("PressStartScale", 1.0f);
    }
    m_config.pressStartAlign = readAlign("PressStartAlign", legacyAlign);
    m_config.typeCharsPerSec = inJson.value("TypeCharsPerSec", m_config.typeCharsPerSec);
    m_config.typeStartDelay = inJson.value("TypeStartDelay", m_config.typeStartDelay);
    m_config.pulseSpeed = inJson.value("PulseSpeed", m_config.pulseSpeed);
    m_config.pulseMinAlpha = inJson.value("PulseMinAlpha", m_config.pulseMinAlpha);
    readFloat4("PressStartColor", m_config.pressStartColor);

    if (inJson.contains("MenuLabels") && inJson["MenuLabels"].is_array() && inJson["MenuLabels"].size() == kMenuCount)
    {
        for (std::size_t i{ 0 }; i < kMenuCount; ++i)
        {
            m_config.menuLabels[i] = inJson["MenuLabels"][i].get<std::string>();
        }
    }
    if (inJson.contains("MenuItemFontPaths") && inJson["MenuItemFontPaths"].is_array() && inJson["MenuItemFontPaths"].size() == kMenuCount)
    {
        for (std::size_t i{ 0 }; i < kMenuCount; ++i)
        {
            m_config.menuItemFontPaths[i] = inJson["MenuItemFontPaths"][i].get<std::string>();
        }
    }
    if (inJson.contains("MenuItemFontSizes") && inJson["MenuItemFontSizes"].is_array() && inJson["MenuItemFontSizes"].size() == kMenuCount)
    {
        for (std::size_t i{ 0 }; i < kMenuCount; ++i)
        {
            m_config.menuItemFontSizes[i] = inJson["MenuItemFontSizes"][i].get<float>();
        }
    }
    else
    {
        const float legacyMenuPx{ legacyFontSize * inJson.value("MenuScale", 1.0f) };
        m_config.menuItemFontSizes.fill(legacyMenuPx);
    }
    readFloat2("MenuAnchorPos", m_config.menuAnchorPos);
    m_config.menuAlign = readAlign("MenuAlign", legacyAlign);
    m_config.menuItemSpacing = inJson.value("MenuItemSpacing", m_config.menuItemSpacing);
    m_config.menuStaggerDelay = inJson.value("MenuStaggerDelay", m_config.menuStaggerDelay);
    readFloat4("NormalColor", m_config.normalColor);
    readFloat4("SelectedColor", m_config.selectedColor);

    m_config.optionsHeaderText = inJson.value("OptionsHeaderText", m_config.optionsHeaderText);
    m_config.optionsHeaderFontPath = inJson.value("OptionsHeaderFontPath", m_config.optionsHeaderFontPath);
    readFloat2("OptionsHeaderPos", m_config.optionsHeaderPos);
    m_config.optionsHeaderFontSize = inJson.value("OptionsHeaderFontSize", m_config.optionsHeaderFontSize);
    m_config.optionsHeaderAlign = readAlign("OptionsHeaderAlign", m_config.optionsHeaderAlign);
    readFloat4("OptionsHeaderColor", m_config.optionsHeaderColor);

    if (inJson.contains("OptionLabels") && inJson["OptionLabels"].is_array())
    {
        const auto& arr{ inJson["OptionLabels"] };
        if (arr.size() == kOptionCount)
        {
            for (std::size_t i{ 0 }; i < kOptionCount; ++i)
            {
                m_config.optionLabels[i] = arr[i].get<std::string>();
            }
        }
        else if (arr.size() == 3)
        {
            // Backwards compatibility with 3-item Scene_Title.json
            m_config.optionLabels[0] = arr[0].get<std::string>();
            m_config.optionLabels[1] = arr[1].get<std::string>();
            m_config.optionLabels[2] = "LANGUAGE";
            m_config.optionLabels[3] = arr[2].get<std::string>();
        }
    }
    m_config.optionsLabelFontPath = inJson.value("OptionsLabelFontPath", m_config.optionsLabelFontPath);
    m_config.optionsValueFontPath = inJson.value("OptionsValueFontPath", m_config.optionsValueFontPath);
    readFloat2("OptionsAnchorPos", m_config.optionsAnchorPos);
    m_config.optionsItemFontSize = inJson.value("OptionsItemFontSize", m_config.optionsItemFontSize);
    m_config.optionsValueFontSize = inJson.value("OptionsValueFontSize", m_config.optionsItemFontSize);
    m_config.optionsLabelAlign = readAlign("OptionsLabelAlign", m_config.optionsLabelAlign);
    m_config.optionsRowSpacing = inJson.value("OptionsRowSpacing", m_config.optionsRowSpacing);

    m_config.sliderTrackSpritePath = inJson.value("SliderTrackSpritePath", m_config.sliderTrackSpritePath);
    m_config.sliderFillSpritePath = inJson.value("SliderFillSpritePath", m_config.sliderFillSpritePath);
    m_config.sliderKnobSpritePath = inJson.value("SliderKnobSpritePath", m_config.sliderKnobSpritePath);
    m_config.sliderOffsetX = inJson.value("SliderOffsetX", m_config.sliderOffsetX);
    m_config.sliderOffsetY = inJson.value("SliderOffsetY", m_config.sliderOffsetY);
    m_config.sliderWidth = inJson.value("SliderWidth", m_config.sliderWidth);
    m_config.sliderHeight = inJson.value("SliderHeight", m_config.sliderHeight);
    m_config.knobWidth = inJson.value("KnobWidth", m_config.knobWidth);
    m_config.knobHeight = inJson.value("KnobHeight", m_config.knobHeight);
    m_config.sliderValueGapX = inJson.value("SliderValueGapX", m_config.sliderValueGapX);
    readFloat4("SliderTrackColor", m_config.sliderTrackColor);
    readFloat4("SliderFillColor", m_config.sliderFillColor);
    readFloat4("SliderKnobNormalColor", m_config.sliderKnobNormalColor);
    readFloat4("SliderKnobSelectedColor", m_config.sliderKnobSelectedColor);

    m_config.showOptionsDivider = inJson.value("ShowOptionsDivider", m_config.showOptionsDivider);
    readFloat2("OptionsDividerOffset", m_config.optionsDividerOffset);
    readFloat2("OptionsDividerSize", m_config.optionsDividerSize);
    readFloat4("OptionsDividerColor", m_config.optionsDividerColor);

    m_config.showCursor = inJson.value("ShowCursor", m_config.showCursor);
    m_config.cursorOffsetX = inJson.value("CursorOffsetX", m_config.cursorOffsetX);
    m_config.cursorSize = inJson.value("CursorSize", m_config.cursorSize);
    m_config.cursorSmoothSpeed = inJson.value("CursorSmoothSpeed", m_config.cursorSmoothSpeed);
    m_config.colorSmoothSpeed = inJson.value("ColorSmoothSpeed", m_config.colorSmoothSpeed);

    m_config.bgmPath = inJson.value("BgmPath", m_config.bgmPath);
    m_config.bgmVolume = inJson.value("BgmVolume", m_config.bgmVolume);
    m_config.typeSfxPath = inJson.value("TypeSfxPath", m_config.typeSfxPath);
    m_config.moveSfxPath = inJson.value("MoveSfxPath", m_config.moveSfxPath);
    m_config.confirmSfxPath = inJson.value("ConfirmSfxPath", m_config.confirmSfxPath);
    m_config.sfxVolume = inJson.value("SfxVolume", m_config.sfxVolume);

    if (m_isInitialized)
    {
        ReloadFonts();
        ReloadSliderSprites();
    }
    ResetSequence(false);
}

namespace
{
    constexpr GamePadButton kTitlePromptPadMask{
        GamePad::BTN_A | GamePad::BTN_B | GamePad::BTN_X | GamePad::BTN_Y |
        GamePad::BTN_START | GamePad::BTN_BACK |
        GamePad::BTN_LEFT_SHOULDER | GamePad::BTN_RIGHT_SHOULDER |
        GamePad::BTN_LEFT_THUMB | GamePad::BTN_RIGHT_THUMB |
        GamePad::BTN_UP | GamePad::BTN_DOWN | GamePad::BTN_LEFT | GamePad::BTN_RIGHT
    };

    [[nodiscard]] bool IsTitleAcceptVirtualKey(int vk) noexcept
    {
        if (vk == VK_RETURN || vk == VK_SPACE) return true;
        if (vk >= 'A' && vk <= 'Z') return true;
        if (vk >= '0' && vk <= '9') return true;
        if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return true;
        return false;
    }
}

bool TitleMenuComponent::IsAnyTitleInputHeld() const noexcept
{
    auto& input{ Input::Instance() };
    const auto& kb{ input.GetKeyboard() };
    const auto& pad{ input.GetGamePad() };
    const auto& mouse{ input.GetMouse() };

    if ((pad.GetButton() & kTitlePromptPadMask) != 0)
    {
        return true;
    }

    if ((mouse.GetButton() & Mouse::BTN_LEFT) != 0)
    {
        return true;
    }

    if (kb.IsPress(VK_ESCAPE) || kb.IsPress(VK_UP) || kb.IsPress(VK_DOWN) || kb.IsPress(VK_LEFT) || kb.IsPress(VK_RIGHT))
    {
        return true;
    }

    for (int vk{ 0x08 }; vk <= 0x69; ++vk)
    {
        if (IsTitleAcceptVirtualKey(vk) && kb.IsPress(vk))
        {
            return true;
        }
    }

    return false;
}

bool TitleMenuComponent::IsAnyTitlePromptTriggered() noexcept
{
    auto& input{ Input::Instance() };
    const auto& kb{ input.GetKeyboard() };
    const auto& pad{ input.GetGamePad() };
    const auto& mouse{ input.GetMouse() };

    if ((pad.GetButtonDown() & kTitlePromptPadMask) != 0)
    {
        input.SetLastUsedDevice(InputDevice::Gamepad);
        return true;
    }

    bool kbOrMouseTriggered{ false };

    if ((mouse.GetButtonDown() & Mouse::BTN_LEFT) != 0 && !ImGui::GetIO().WantCaptureMouse)
    {
        kbOrMouseTriggered = true;
    }

    if (!kbOrMouseTriggered)
    {
        for (int vk{ 0x08 }; vk <= 0x69; ++vk)
        {
            if (IsTitleAcceptVirtualKey(vk) && kb.IsTriggered(vk))
            {
                kbOrMouseTriggered = true;
                break;
            }
        }
    }

    if (kbOrMouseTriggered)
    {
        input.SetLastUsedDevice(InputDevice::Keyboard);
        return true;
    }

    return false;
}

bool TitleMenuComponent::IsUpTriggered() noexcept
{
    auto& input{ Input::Instance() };
    auto& kb{ input.GetKeyboard() };
    auto& pad{ input.GetGamePad() };

    const bool kbUp{ kb.IsTriggered('W') || kb.IsTriggered(VK_UP) };
    const bool dpadUp{ (pad.GetButtonDown() & GamePad::BTN_UP) != 0 };

    const bool analogUp{ pad.GetAxisLY() > kThumbstickThreshold };
    const bool analogUpTrigger{ analogUp && !m_analogUpWasPressed };
    m_analogUpWasPressed = analogUp;

    if (kbUp) input.SetLastUsedDevice(InputDevice::Keyboard);
    if (dpadUp || analogUpTrigger) input.SetLastUsedDevice(InputDevice::Gamepad);

    return kbUp || dpadUp || analogUpTrigger;
}

bool TitleMenuComponent::IsDownTriggered() noexcept
{
    auto& input{ Input::Instance() };
    auto& kb{ input.GetKeyboard() };
    auto& pad{ input.GetGamePad() };

    const bool kbDown{ kb.IsTriggered('S') || kb.IsTriggered(VK_DOWN) };
    const bool dpadDown{ (pad.GetButtonDown() & GamePad::BTN_DOWN) != 0 };

    const bool analogDown{ pad.GetAxisLY() < -kThumbstickThreshold };
    const bool analogDownTrigger{ analogDown && !m_analogDownWasPressed };
    m_analogDownWasPressed = analogDown;

    if (kbDown) input.SetLastUsedDevice(InputDevice::Keyboard);
    if (dpadDown || analogDownTrigger) input.SetLastUsedDevice(InputDevice::Gamepad);

    return kbDown || dpadDown || analogDownTrigger;
}

int TitleMenuComponent::GetHorizontalSliderStep(float dt) noexcept
{
    auto& input{ Input::Instance() };
    auto& kb{ input.GetKeyboard() };
    auto& pad{ input.GetGamePad() };

    const bool kbLeftTrig{ kb.IsTriggered('A') || kb.IsTriggered(VK_LEFT) };
    const bool kbRightTrig{ kb.IsTriggered('D') || kb.IsTriggered(VK_RIGHT) };
    const bool padLeftTrig{ (pad.GetButtonDown() & GamePad::BTN_LEFT) != 0 };
    const bool padRightTrig{ (pad.GetButtonDown() & GamePad::BTN_RIGHT) != 0 };

    const float padX{ pad.GetAxisLX() };
    const bool analogLeft{ padX < -kThumbstickThreshold };
    const bool analogRight{ padX > kThumbstickThreshold };
    const bool analogLeftTrig{ analogLeft && !m_analogLeftWasPressed };
    const bool analogRightTrig{ analogRight && !m_analogRightWasPressed };
    m_analogLeftWasPressed = analogLeft;
    m_analogRightWasPressed = analogRight;

    if (kbLeftTrig || kbRightTrig) input.SetLastUsedDevice(InputDevice::Keyboard);
    if (padLeftTrig || padRightTrig || analogLeftTrig || analogRightTrig) input.SetLastUsedDevice(InputDevice::Gamepad);

    if (kbLeftTrig || padLeftTrig || analogLeftTrig)
    {
        m_sliderHoldTimer = 0.0f;
        return -1;
    }
    if (kbRightTrig || padRightTrig || analogRightTrig)
    {
        m_sliderHoldTimer = 0.0f;
        return 1;
    }

    // Safe hold repeat (only fires when game window has keyboard/pad focus)
    const bool holdLeft{ kb.IsPress('A') || kb.IsPress(VK_LEFT) || ((pad.GetButton() & GamePad::BTN_LEFT) != 0) || analogLeft };
    const bool holdRight{ kb.IsPress('D') || kb.IsPress(VK_RIGHT) || ((pad.GetButton() & GamePad::BTN_RIGHT) != 0) || analogRight };

    if (holdLeft == holdRight)
    {
        m_sliderHoldTimer = 0.0f;
        return 0;
    }

    m_sliderHoldTimer += dt;
    if (m_sliderHoldTimer >= kSliderHoldInitialDelay)
    {
        m_sliderHoldTimer -= kSliderHoldRepeatRate;
        return holdRight ? 1 : -1;
    }

    return 0;
}

bool TitleMenuComponent::IsConfirmTriggered(bool allowSpace) noexcept
{
    auto& input{ Input::Instance() };
    auto& kb{ input.GetKeyboard() };
    auto& pad{ input.GetGamePad() };

    bool kbConfirm{ kb.IsTriggered(VK_RETURN) };
    if (allowSpace)
    {
        kbConfirm = kbConfirm || kb.IsTriggered(VK_SPACE);
    }

    // Main Menu Standard: Only South face button (Xbox A) confirms menu items
    const bool padConfirm{ (pad.GetButtonDown() & GamePad::BTN_A) != 0 };

    if (kbConfirm) input.SetLastUsedDevice(InputDevice::Keyboard);
    if (padConfirm) input.SetLastUsedDevice(InputDevice::Gamepad);

    return kbConfirm || padConfirm;
}

bool TitleMenuComponent::IsBackTriggered() noexcept
{
    auto& input{ Input::Instance() };
    const bool kbBack{ input.GetKeyboard().IsTriggered(VK_ESCAPE) };
    const bool padBack{ (input.GetGamePad().GetButtonDown() & GamePad::BTN_B) != 0 };

    if (kbBack) input.SetLastUsedDevice(InputDevice::Keyboard);
    if (padBack) input.SetLastUsedDevice(InputDevice::Gamepad);

    return kbBack || padBack;
}