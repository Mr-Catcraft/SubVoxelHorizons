#pragma once

#include "ui/widgets/widget.hpp"
#include <memory>
#include <vector>

namespace ui::widgets {

class Panel : public Widget {
public:
    Color backgroundColor{0.08f, 0.09f, 0.12f, 0.85f};
    Color borderColor{0.25f, 0.28f, 0.34f, 0.90f};
    float borderThickness = 1.0f;
    std::vector<std::unique_ptr<Widget>> children;
};

}
