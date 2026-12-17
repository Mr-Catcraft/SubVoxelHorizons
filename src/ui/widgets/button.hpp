#pragma once

#include "ui/widgets/widget.hpp"
#include <functional>
#include <string>

namespace ui::widgets {

class Button : public Widget {
public:
    std::string text;
    Color normalColor{0.16f, 0.18f, 0.22f, 0.92f};
    Color hoverColor{0.24f, 0.27f, 0.33f, 0.96f};
    Color pressedColor{0.12f, 0.14f, 0.18f, 1.0f};
    Color disabledColor{0.10f, 0.11f, 0.13f, 0.50f};
    Color textColor{0.96f, 0.97f, 0.99f, 1.0f};
    std::function<void()> onClick;
};

}
