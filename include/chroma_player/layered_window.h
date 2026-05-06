#pragma once

#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#endif

namespace chroma_player {

class LayeredWindow {
public:
    LayeredWindow();
    ~LayeredWindow();

    bool create(int width, int height);
    void destroy();

    // Update window content with BGRA data
    void updateFrame(const uint8_t* bgraData, int width, int height);

    // Window operations
    void resize(int width, int height);
    void setPosition(int x, int y);

    int getWidth() const;
    int getHeight() const;

    // Aspect ratio calculation helper
    static int calculateHeight(int targetWidth, int originalWidth, int originalHeight);
    static int calculateWidth(int targetHeight, int originalWidth, int originalHeight);

#ifdef _WIN32
    HWND getHandle() const;

    // Window procedure (must be public for Win32 callback)
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
#endif

private:
#ifdef _WIN32
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void registerWindowClass();

    HWND hwnd_ = nullptr;
    HDC hdcMem_ = nullptr;
    HBITMAP hBitmap_ = nullptr;

    // Original video dimensions for aspect ratio
    int originalWidth_ = 0;
    int originalHeight_ = 0;

    // Resize edge detection
    static constexpr int kResizeBorder = 20;
#endif
    int width_ = 0;
    int height_ = 0;
};

} // namespace chroma_player
