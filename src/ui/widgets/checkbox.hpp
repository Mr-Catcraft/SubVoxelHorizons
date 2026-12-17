#pragma once

#include "ui/widgets/widget.hpp"
#include <functional>
#include <string>

namespace ui::widgets {

class Checkbox : public Widget {
public:
    std::string label;
    bool checked = false;
    Color boxColor{0.16f, 0.18f, 0.22f, 0.92f};
    Color checkColor{0.35f, 0.80f, 0.50f, 1.0f};
    Color textColor{0.96f, 0.97f, 0.99f, 1.0f};
    std::function<void(bool)> onToggle;

    void setChecked(bool value) {
        if (checked != value) {
            checked = value;
            if (onToggle) onToggle(checked);
        }
    }
};

}
