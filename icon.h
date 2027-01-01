#pragma once
#include "battery.h"
#include <windows.h>
#include <vector>

// Draw a 16-pixel grid at the system tray size.
inline HICON makeIcon(const Battery& battery, int size) {
    constexpr BYTE largeDigits[][10] = {
        {14, 27, 27, 27, 27, 27, 27, 27, 27, 14}, // 0
        { 4, 12, 28, 12, 12, 12, 12, 12, 12, 30},
        {14, 27,  3,  3,  6, 12, 24, 24, 31, 31},
        {30,  3,  3,  3, 14,  3,  3,  3,  3, 30},
        { 6,  6, 14, 14, 22, 22, 31, 31,  6,  6},
        {31, 31, 24, 24, 30,  3,  3,  3, 27, 14},
        {14, 25, 24, 24, 30, 27, 27, 27, 27, 14},
        {31, 31,  3,  3,  6,  6, 12, 12, 12, 12},
        {14, 27, 27, 27, 14, 27, 27, 27, 27, 14},
        {14, 27, 27, 27, 27, 15,  3,  3, 19, 14}
    };
    DWORD color = battery.level > 50 ? 0xff65eb88 : battery.level > 20 ? 0xffffdc54 : 0xffff6969;
    std::vector<DWORD> pixels(size * size);
    auto dot = [&](int x, int y, DWORD ink) {
        for (int row = y * size / 16; row < (y + 1) * size / 16; ++row)
            for (int col = x * size / 16; col < (x + 1) * size / 16; ++col)
                pixels[row * size + col] = ink;
    };
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            if (battery.level >= 0) {
                dot(x, y, 0xff19202a);
                continue;
            }
            if ((x == 0 || x == 15) && (y == 0 || y == 15)) continue;
            bool border = x == 0 || x == 15 || y == 0 || y == 15;
            dot(x, y, border ? 0xffb7bec7 : 0xff19202a);
        }
    if (battery.level < 0) {
        DWORD ink = battery.state == State::Error ? 0xffffb557 : 0xffd0d5de;
        for (int i = 4; i < 12; ++i) {
            dot(i, i, ink);
            dot(i, 15-i, ink);
            dot(i, i+1, ink);
            dot(i, 14-i, ink);
        }
    } else {
        auto number = std::to_string(battery.level);
        int start = number.size() == 1 ? 5 : 2;
        if (battery.level == 100) {
            // Reserve two columns for the leading 1 and one for spacing.
            for (int y = 3; y < 13; ++y) {
                dot(1, y, color);
                dot(2, y, color);
            }
            number = "00";
            start = 4;
        }
        for (char digit : number) {
            for (int y = 0; y < 10; ++y)
                for (int x = 0; x < 5; ++x)
                    if (largeDigits[digit - '0'][y] & (16 >> x)) dot(start + x, y + 3, color);
            start += 7;
        }
        if (battery.state == State::Charging)
            for (int x = 2; x < 14; ++x) dot(x, 14, 0xffff922e);
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = size;
    info.bmiHeader.biHeight = -size;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP image = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!image) return nullptr;
    memcpy(bits, pixels.data(), pixels.size() * sizeof(DWORD));
    std::vector<BYTE> mask(((size + 15) / 16) * 2 * size);
    HBITMAP mono = CreateBitmap(size, size, 1, 1, mask.data());
    ICONINFO icon{TRUE, 0, 0, mono, image};
    HICON result = mono ? CreateIconIndirect(&icon) : nullptr;
    if (mono) DeleteObject(mono);
    DeleteObject(image);
    return result;
}
