#pragma once

#include <GLFW/glfw3.h>
#include <array>
#include <cstdint>
#include <string>

namespace app {

enum class ActionId : size_t {
    MoveForward = 0,
    MoveBackward,
    MoveLeft,
    MoveRight,
    Jump,
    Sprint,
    BreakBlock,
    PlaceBlock,
    ToggleDebugF3,
    ToggleFly,
    Count
};

struct KeyBinding {
    int device = 0;
    int code = GLFW_KEY_UNKNOWN;
};

struct GameSettings {
    int fpsLimit = 0;
    int msaaSamples = 4;
    bool enableFarChunks = false;
    float brightness = 1.0f;
    float fovDegrees = 65.0f;

    float mouseSensitivity = 0.10f;
    std::array<KeyBinding, static_cast<size_t>(ActionId::Count)> bindings{{
        KeyBinding{0, GLFW_KEY_W},
        KeyBinding{0, GLFW_KEY_S},
        KeyBinding{0, GLFW_KEY_A},
        KeyBinding{0, GLFW_KEY_D},
        KeyBinding{0, GLFW_KEY_SPACE},
        KeyBinding{0, GLFW_KEY_LEFT_SHIFT},
        KeyBinding{1, GLFW_MOUSE_BUTTON_LEFT},
        KeyBinding{1, GLFW_MOUSE_BUTTON_RIGHT},
        KeyBinding{0, GLFW_KEY_F3},
        KeyBinding{0, GLFW_KEY_F},
    }};
};

inline std::string actionLabel(ActionId id) {
    switch (id) {
        case ActionId::MoveForward: return "ВПЕРЁД";
        case ActionId::MoveBackward: return "НАЗАД";
        case ActionId::MoveLeft: return "ВЛЕВО";
        case ActionId::MoveRight: return "ВПРАВО";
        case ActionId::Jump: return "ПРЫЖОК";
        case ActionId::Sprint: return "УСКОРЕНИЕ";
        case ActionId::BreakBlock: return "СЛОМАТЬ БЛОК";
        case ActionId::PlaceBlock: return "ПОСТАВИТЬ БЛОК";
        case ActionId::ToggleDebugF3: return "ОТЛАДКА F3";
        case ActionId::ToggleFly: return "СМЕНИТЬ РЕЖИМ";
        case ActionId::Count:
        default: return "";
    }
}

inline std::string bindingLabel(const KeyBinding& b) {
    if (b.device == 1) {
        if (b.code == GLFW_MOUSE_BUTTON_LEFT) return "ЛКМ";
        if (b.code == GLFW_MOUSE_BUTTON_RIGHT) return "ПКМ";
        if (b.code == GLFW_MOUSE_BUTTON_MIDDLE) return "СКМ";
        return "МЫШЬ " + std::to_string(b.code + 1);
    }
    if (b.code == GLFW_KEY_UNKNOWN) return "НЕ ЗАДАНО";
    if (b.code >= GLFW_KEY_A && b.code <= GLFW_KEY_Z) {
        return std::string(1, static_cast<char>('A' + (b.code - GLFW_KEY_A)));
    }
    if (b.code >= GLFW_KEY_0 && b.code <= GLFW_KEY_9) {
        return std::string(1, static_cast<char>('0' + (b.code - GLFW_KEY_0)));
    }
    if (b.code >= GLFW_KEY_F1 && b.code <= GLFW_KEY_F12) {
        return "F" + std::to_string(1 + (b.code - GLFW_KEY_F1));
    }
    switch (b.code) {
        case GLFW_KEY_SPACE: return "ПРОБЕЛ";
        case GLFW_KEY_LEFT_SHIFT: return "L-SHIFT";
        case GLFW_KEY_RIGHT_SHIFT: return "R-SHIFT";
        case GLFW_KEY_LEFT_CONTROL: return "L-CTRL";
        case GLFW_KEY_RIGHT_CONTROL: return "R-CTRL";
        case GLFW_KEY_LEFT_ALT: return "L-ALT";
        case GLFW_KEY_RIGHT_ALT: return "R-ALT";
        case GLFW_KEY_TAB: return "TAB";
        case GLFW_KEY_ENTER: return "ENTER";
        case GLFW_KEY_BACKSPACE: return "BACKSPACE";
        case GLFW_KEY_UP: return "ВВЕРХ";
        case GLFW_KEY_DOWN: return "ВНИЗ";
        case GLFW_KEY_LEFT: return "ВЛЕВО";
        case GLFW_KEY_RIGHT: return "ВПРАВО";
        case GLFW_KEY_ESCAPE: return "ESC";
        default: break;
    }
    const int scancode = glfwGetKeyScancode(b.code);
    const char* name = glfwGetKeyName(b.code, scancode);
    if (name && name[0] != '\0') {
        std::string s(name);
        for (char& c : s) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        }
        return s;
    }
    return "КЛАВИША " + std::to_string(b.code);
}

}
