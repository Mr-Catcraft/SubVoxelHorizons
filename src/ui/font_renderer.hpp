#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ui::font {

struct GlyphBitmap {
    uint8_t rows[8]{};
};

GlyphBitmap glyphForCodepoint(uint32_t cp);
std::vector<uint32_t> decodeUtf8(const std::string& text);

void drawChar(
    std::vector<uint32_t>& pixels, uint32_t imgW, uint32_t imgH,
    int x, int y, int scale, uint32_t cp, uint32_t fgColor);

void drawString(
    std::vector<uint32_t>& pixels, uint32_t imgW, uint32_t imgH,
    int x, int y, int scale, const std::string& text, uint32_t fgColor);

void drawStringOutlined(
    std::vector<uint32_t>& pixels, uint32_t imgW, uint32_t imgH,
    int x, int y, int scale, const std::string& text,
    uint32_t fgColor, uint32_t outlineColor);

int measureStringWidth(const std::string& text, int scale);

}
