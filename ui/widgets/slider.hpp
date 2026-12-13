#pragma once

#include "ui/widgets/widget.hpp"
#include <algorithm>
#include <functional>
#include <string>

namespace ui::widgets {

class Slider : public Widget {
public:
    std::string label;
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float value = 0.5f;
    float step = 0.0f;
    bool dragging = false;
    Color trackColor{0.14f, 0.16f, 0.20f, 0.90f};
    Color fillColor{0.35f, 0.65f, 0.95f, 0.95f};
    Color thumbColor{0.95f, 0.96f, 0.98f, 1.0f};
    std::function<void(float)> onChange;

    void setValue(float newValue) {
        const float lo = std::min(minValue, maxValue);
        const float hi = std::max(minValue, maxValue);
        float clamped = std::clamp(newValue, lo, hi);
        if (step > 0.0f) {
            clamped = lo + std::round((clamped - lo) / step) * step;
            clamped = std::clamp(clamped, lo, hi);
        }
        if (clamped != value) {
            value = clamped;
            if (onChange) onChange(value);
        }
    }
};

}
