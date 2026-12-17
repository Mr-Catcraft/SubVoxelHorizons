#pragma once

#include "ui/widgets/widget.hpp"
#include <algorithm>
#include <memory>
#include <vector>

namespace ui::widgets {

class ScrollView : public Widget {
public:
    float contentHeight = 0.0f;
    float scrollY = 0.0f;
    float scrollSpeed = 36.0f;
    Color trackColor{0.12f, 0.13f, 0.16f, 0.65f};
    Color thumbColor{0.45f, 0.49f, 0.57f, 0.85f};
    std::vector<std::unique_ptr<Widget>> children;

    float maxScroll() const {
        return std::max(0.0f, contentHeight - bounds.h);
    }

    void setScroll(float y) {
        scrollY = std::clamp(y, 0.0f, maxScroll());
    }

    bool onScroll(float mx, float my, float xOffset, float yOffset) override {
        (void)xOffset;
        if (!visible || !enabled || !bounds.contains(mx, my)) return false;
        const float maxS = maxScroll();
        if (maxS <= 0.0f) return false;
        setScroll(scrollY - yOffset * scrollSpeed);
        return true;
    }
};

}
