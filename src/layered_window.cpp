#include "chroma_player/layered_window.h"
#include <cstring>
#include <iostream>

#ifdef _WIN32
#include <windowsx.h>  // GET_X_LPARAM, GET_Y_LPARAM
#endif

namespace chroma_player {

LayeredWindow::LayeredWindow() = default;
LayeredWindow::~LayeredWindow() { destroy(); }

int LayeredWindow::getWidth() const { return width_; }
int LayeredWindow::getHeight() const { return height_; }

int LayeredWindow::calculateHeight(int targetWidth, int originalWidth, int originalHeight) {
    if (originalWidth == 0) return 0;
    return (targetWidth * originalHeight) / originalWidth;
}

int LayeredWindow::calculateWidth(int targetHeight, int originalWidth, int originalHeight) {
    if (originalHeight == 0) return 0;
    return (targetHeight * originalWidth) / originalHeight;
}

#ifdef _WIN32

static const wchar_t* kWindowClassName = L"ChromaPlayerLayeredWindow";
static bool sClassRegistered = false;

HWND LayeredWindow::getHandle() const { return hwnd_; }

void LayeredWindow::registerWindowClass() {
    if (sClassRegistered) return;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = LayeredWindow::WindowProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;
    wc.cbWndExtra = sizeof(LONG_PTR);  // Space for storing 'this' pointer

    if (!RegisterClassExW(&wc)) {
        DWORD error = GetLastError();
        char errorMsg[256];
        FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                      nullptr, error, 0, errorMsg, sizeof(errorMsg), nullptr);
        std::cerr << "RegisterClassExW failed with error " << error << ": " << errorMsg << std::endl;
        return;
    }
    
    sClassRegistered = true;
}

bool LayeredWindow::create(int width, int height) {
    if (width <= 0 || height <= 0) return false;

    width_ = width;
    height_ = height;
    originalWidth_ = width;
    originalHeight_ = height;

    registerWindowClass();
    
    // Check if class was registered successfully
    if (!sClassRegistered) {
        std::cerr << "Window class registration failed" << std::endl;
        return false;
    }

    // Create borderless layered window with WS_POPUP and WS_EX_LAYERED | WS_EX_TOPMOST
    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST,
        kWindowClassName,
        L"Chroma Player",
        WS_POPUP | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        width_, height_,
        nullptr, nullptr,
        GetModuleHandle(nullptr),
        this  // Pass this pointer for WM_NCCREATE
    );

    if (!hwnd_) {
        DWORD error = GetLastError();
        char errorMsg[256];
        FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                      nullptr, error, 0, errorMsg, sizeof(errorMsg), nullptr);
        std::cerr << "CreateWindowExW failed with error " << error << ": " << errorMsg << std::endl;
        return false;
    }

    // Create memory DC and bitmap for UpdateLayeredWindow
    HDC hdcScreen = GetDC(nullptr);
    hdcMem_ = CreateCompatibleDC(hdcScreen);
    ReleaseDC(nullptr, hdcScreen);

    if (!hdcMem_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }

    // Create a 32-bit BGRA DIB section
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width_;
    bmi.bmiHeader.biHeight = -height_;  // Top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    hBitmap_ = CreateDIBSection(hdcMem_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBitmap_) {
        DeleteDC(hdcMem_);
        hdcMem_ = nullptr;
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }

    SelectObject(hdcMem_, hBitmap_);

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);

    // Process initial messages to ensure window is properly created
    MSG msg;
    while (PeekMessage(&msg, hwnd_, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    return true;
}

void LayeredWindow::destroy() {
    if (hBitmap_) {
        DeleteObject(hBitmap_);
        hBitmap_ = nullptr;
    }
    if (hdcMem_) {
        DeleteDC(hdcMem_);
        hdcMem_ = nullptr;
    }
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    width_ = 0;
    height_ = 0;
}

void LayeredWindow::updateFrame(const uint8_t* bgraData, int width, int height) {
    if (!hwnd_ || !hdcMem_ || !bgraData) return;

    // Get current window size (may have been resized by user)
    RECT rc;
    GetWindowRect(hwnd_, &rc);
    int displayWidth = rc.right - rc.left;
    int displayHeight = rc.bottom - rc.top;
    if (displayWidth <= 0 || displayHeight <= 0) return;

    // Recreate display bitmap if window size changed
    if (displayWidth != width_ || displayHeight != height_) {
        if (hBitmap_) {
            DeleteObject(hBitmap_);
            hBitmap_ = nullptr;
        }

        width_ = displayWidth;
        height_ = displayHeight;

        BITMAPINFO bmiDst = {};
        bmiDst.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmiDst.bmiHeader.biWidth = displayWidth;
        bmiDst.bmiHeader.biHeight = -displayHeight;  // Top-down
        bmiDst.bmiHeader.biPlanes = 1;
        bmiDst.bmiHeader.biBitCount = 32;
        bmiDst.bmiHeader.biCompression = BI_RGB;

        void* dstBits = nullptr;
        hBitmap_ = CreateDIBSection(hdcMem_, &bmiDst, DIB_RGB_COLORS, &dstBits, nullptr, 0);
        if (!hBitmap_) return;
        SelectObject(hdcMem_, hBitmap_);
    }

    // Get pointer to display bitmap bits
    BITMAP bm;
    GetObject(hBitmap_, sizeof(bm), &bm);
    if (!bm.bmBits) return;

    uint8_t* dst = static_cast<uint8_t*>(bm.bmBits);

    if (displayWidth == width && displayHeight == height) {
        // Same size: direct copy
        std::memcpy(dst, bgraData, static_cast<size_t>(width) * height * 4);
    } else {
        // Different size: manual nearest-neighbor scale preserving alpha
        for (int y = 0; y < displayHeight; ++y) {
            int srcY = y * height / displayHeight;
            const uint8_t* srcRow = bgraData + static_cast<size_t>(srcY) * width * 4;
            uint8_t* dstRow = dst + static_cast<size_t>(y) * bm.bmWidthBytes;
            for (int x = 0; x < displayWidth; ++x) {
                int srcX = x * width / displayWidth;
                const uint8_t* srcPixel = srcRow + srcX * 4;
                uint8_t* dstPixel = dstRow + x * 4;
                dstPixel[0] = srcPixel[0]; // B
                dstPixel[1] = srcPixel[1]; // G
                dstPixel[2] = srcPixel[2]; // R
                dstPixel[3] = srcPixel[3]; // A
            }
        }
    }

    // Use UpdateLayeredWindow with current display size
    POINT ptSrc = {0, 0};
    SIZE sizeWnd = {displayWidth, displayHeight};
    BLENDFUNCTION blend = {};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    POINT ptPos;
    ptPos.x = rc.left;
    ptPos.y = rc.top;

    UpdateLayeredWindow(hwnd_, nullptr, &ptPos, &sizeWnd,
                        hdcMem_, &ptSrc, 0, &blend, ULW_ALPHA);
}

void LayeredWindow::resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    width_ = width;
    height_ = height;

    if (hwnd_) {
        SetWindowPos(hwnd_, nullptr, 0, 0, width_, height_,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void LayeredWindow::setPosition(int x, int y) {
    if (hwnd_) {
        SetWindowPos(hwnd_, nullptr, x, y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

LRESULT CALLBACK LayeredWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    LayeredWindow* self = nullptr;

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCT*>(lParam);
        self = static_cast<LayeredWindow*>(cs->lpCreateParams);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return DefWindowProc(hwnd, msg, wParam, lParam);  // Must return DefWindowProc for WM_NCCREATE
    } else {
        self = reinterpret_cast<LayeredWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->handleMessage(msg, wParam, lParam);
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}

LRESULT LayeredWindow::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCHITTEST: {
        // Get cursor position in window coordinates
        POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);

        RECT rc;
        GetClientRect(hwnd_, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        // Check resize borders first
        bool onLeft = pt.x < kResizeBorder;
        bool onRight = pt.x >= w - kResizeBorder;
        bool onTop = pt.y < kResizeBorder;
        bool onBottom = pt.y >= h - kResizeBorder;

        if (onTop && onLeft) return HTTOPLEFT;
        if (onTop && onRight) return HTTOPRIGHT;
        if (onBottom && onLeft) return HTBOTTOMLEFT;
        if (onBottom && onRight) return HTBOTTOMRIGHT;
        if (onLeft) return HTLEFT;
        if (onRight) return HTRIGHT;
        if (onTop) return HTTOP;
        if (onBottom) return HTBOTTOM;

        // Content area allows drag-to-move
        return HTCAPTION;
    }

    case WM_SIZING: {
        // Maintain aspect ratio during resize
        if (originalWidth_ == 0 || originalHeight_ == 0) break;

        RECT* rect = reinterpret_cast<RECT*>(lParam);
        int newWidth = rect->right - rect->left;
        int newHeight = rect->bottom - rect->top;

        double aspectRatio = static_cast<double>(originalWidth_) / originalHeight_;

        switch (wParam) {
        case WMSZ_LEFT:
        case WMSZ_RIGHT:
            // Width changed, adjust height
            newHeight = static_cast<int>(newWidth / aspectRatio);
            rect->bottom = rect->top + newHeight;
            break;
        case WMSZ_TOP:
        case WMSZ_BOTTOM:
            // Height changed, adjust width
            newWidth = static_cast<int>(newHeight * aspectRatio);
            rect->right = rect->left + newWidth;
            break;
        case WMSZ_TOPLEFT:
        case WMSZ_TOPRIGHT:
        case WMSZ_BOTTOMLEFT:
        case WMSZ_BOTTOMRIGHT:
            // Corner resize: use width as primary
            newHeight = static_cast<int>(newWidth / aspectRatio);
            if (wParam == WMSZ_TOPLEFT || wParam == WMSZ_TOPRIGHT) {
                rect->top = rect->bottom - newHeight;
            } else {
                rect->bottom = rect->top + newHeight;
            }
            break;
        }

        return TRUE;
    }

    case WM_SIZE: {
        if (wParam != SIZE_MINIMIZED) {
            width_ = LOWORD(lParam);
            height_ = HIWORD(lParam);
        }
        break;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProc(hwnd_, msg, wParam, lParam);
}

#else
// Non-Windows stubs
bool LayeredWindow::create(int width, int height) {
    if (width <= 0 || height <= 0) return false;
    width_ = width;
    height_ = height;
    return false;
}

void LayeredWindow::destroy() {
    width_ = 0;
    height_ = 0;
}

void LayeredWindow::updateFrame(const uint8_t* /*bgraData*/, int /*width*/, int /*height*/) {}

void LayeredWindow::resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    width_ = width;
    height_ = height;
}

void LayeredWindow::setPosition(int /*x*/, int /*y*/) {}

#endif

} // namespace chroma_player
