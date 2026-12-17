#pragma once

namespace ui::widgets {

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool contains(float px, float py) const {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

class Widget {
public:
    virtual ~Widget() = default;

    Rect bounds{0.0f, 0.0f, 0.0f, 0.0f};
    bool visible = true;
    bool enabled = true;
    bool hovered = false;
    bool pressed = false;

    virtual void update(float dt) { (void)dt; }

    virtual bool onMouseMove(float mx, float my) {
        if (!visible || !enabled) {
            hovered = false;
            return false;
        }
        hovered = bounds.contains(mx, my);
        return hovered;
    }

    virtual bool onMouseDown(float mx, float my, int button) {
        (void)button;
        if (!visible || !enabled) return false;
        if (bounds.contains(mx, my)) {
            pressed = true;
            return true;
        }
        return false;
    }

    virtual bool onMouseUp(float mx, float my, int button) {
        (void)button;
        if (!visible || !enabled) {
            pressed = false;
            return false;
        }
        const bool wasPressed = pressed;
        pressed = false;
        return wasPressed && bounds.contains(mx, my);
    }

    virtual bool onScroll(float mx, float my, float xOffset, float yOffset) {
        (void)mx;
        (void)my;
        (void)xOffset;
        (void)yOffset;
        return false;
    }
};

}
