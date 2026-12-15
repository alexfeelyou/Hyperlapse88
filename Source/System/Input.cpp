#include "System/Input.h"
#include "EditorManager.h"

void Input::Initialize(HWND hWnd)
{
	gamePad = std::make_unique<GamePad>();
	mouse = std::make_unique<Mouse>(hWnd);
	keyboard = std::make_unique<Keyboard>();

    ::GetCursorPos(&m_lastMousePos);
}

void Input::Update()
{
	gamePad->Update();
	mouse->Update();
	keyboard->Update();
    
    // ---------------------------------------------------------
    // GAMEPAD DETECTION
    // ---------------------------------------------------------
    constexpr float analogDeadzone{ 0.15f };

    const bool isGamepadActive{
        gamePad->GetButton() != 0 ||
        std::abs(gamePad->GetAxisLX()) > analogDeadzone ||
        std::abs(gamePad->GetAxisLY()) > analogDeadzone ||
        std::abs(gamePad->GetAxisRX()) > analogDeadzone ||
        std::abs(gamePad->GetAxisRY()) > analogDeadzone ||
        gamePad->GetTriggerL() > analogDeadzone ||
        gamePad->GetTriggerR() > analogDeadzone
    };

    // ---------------------------------------------------------
    // KEYBOARD & MOUSE DETECTION (With Jitter Guard)
    // ---------------------------------------------------------
    bool isKbmActive{ false };

    // Mouse Jitter Guard (Requires a move of > 1 pixel to trigger)
    POINT currentMousePos{};
    if (::GetCursorPos(&currentMousePos))
    {
        const int deltaX{ std::abs(currentMousePos.x - m_lastMousePos.x) };
        const int deltaY{ std::abs(currentMousePos.y - m_lastMousePos.y) };

        if (deltaX > 1 || deltaY > 1)
        {
            isKbmActive = true;
        }
        m_lastMousePos = currentMousePos; // Always update history
    }

    // Full Keyboard Polling (ignores CapsLock/IME toggle keys so Japanese IME switching doesn't false-trigger)
    if (!isKbmActive)
    {
        for (int vk{ 0x08 }; vk <= 0xFE; ++vk)
        {
            if (vk == VK_CAPITAL || vk == VK_NUMLOCK || vk == VK_SCROLL ||
                (vk >= VK_KANA && vk <= VK_KANJI) || vk == VK_PROCESSKEY)
            {
                continue;
            }
            if (keyboard->IsPress(vk))
            {
                isKbmActive = true;
                break;
            }
        }
    }

    // ---------------------------------------------------------
    // RESOLVE CONFLICT & UPDATE OS
    // ---------------------------------------------------------
    // If someone mashes both, Gamepad wins priority to prevent rapid flickering
    if (isGamepadActive) {
        m_lastUsedDevice = InputDevice::Gamepad;
    }
    else if (isKbmActive) {
        m_lastUsedDevice = InputDevice::Keyboard;
    }

    UpdateCursorVisibility();
}

void Input::UpdateCursorVisibility() noexcept
{
    // Always keep OS cursor visible while interacting with the ImGui Editor
    const bool isPlayMode{ EditorManager::Instance().GetEditorMode() == EditorMode::Play };
    const bool shouldBeVisible{ !isPlayMode || (m_lastUsedDevice == InputDevice::Keyboard) };

    // Early Exit
    if (m_isCursorVisible == shouldBeVisible) return;

    m_isCursorVisible = shouldBeVisible;

    // Safely force the OS internal counter to cross the 0 threshold.
    if (shouldBeVisible)
    {
        while (::ShowCursor(TRUE) < 0);
    }
    else
    {
        while (::ShowCursor(FALSE) >= 0);
    }
}