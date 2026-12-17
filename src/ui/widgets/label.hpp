#pragma once

#include "ui/widgets/widget.hpp"
#include <string>

namespace ui::widgets {

enum class TextAlign {
    Left,
    Center,
    Right
};

class Label : public Widget {
public:
    std::string text;
    Color textColor{0.96f, 0.97f, 0.99f, 1.0f};
    float scale = 1.0f;
    TextAlign align = TextAlign::Left;
};

}
