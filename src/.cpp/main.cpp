#include "main.h"
#include "fonts.h"
#include "images.h"
#include <atomic>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <thread>
#include <ctime>
#include <string>
#include <random>
#include "resource.h"
#include "Loader.h"
#include <windows.h>
#include <shellapi.h>
#include <cstring>
#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif

static std::atomic<int> g_injectResult{ 0 };
static bool injectionFinished = false;

const char* statusMessages[] = {
    "Preparing...", "Injecting...", "Bypassing...",
    "Almost done...", "Loading modules..."
};
std::mt19937 g_rng;
std::string g_statusText;

std::string GetRandomStatus()
{
    std::uniform_int_distribution<> dis(
        0, static_cast<int>((sizeof(statusMessages) / sizeof(statusMessages[0])) - 1));
    return std::string(statusMessages[dis(g_rng)]);
}

static ID3D11Device* g_pd3dDevice = nullptr;
static ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
static IDXGISwapChain* g_pSwapChain = nullptr;
static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
static ID3D11ShaderResourceView* g_tf2Icon = nullptr;
static ID3D11ShaderResourceView* g_discordIcon = nullptr;
static bool g_imguiDx11Ready = false;

bool CreateDeviceD3D(HWND hWnd);
void CleanupDeviceD3D();
void CreateRenderTarget();
void CleanupRenderTarget();
bool CreateTF2IconTexture();
bool CreateDiscordIconTexture();
bool RecreateDeviceD3D(HWND hWnd);
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

ImFont* InterSemi = nullptr;
ImFont* InterBold = nullptr;
ImFont* MinecraftFont = nullptr;

static ImFont* LoadEmbeddedMinecraftFont(ImGuiIO& io)
{
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_MINECRAFT), RT_RCDATA);
    if (!resource)
        return nullptr;

    const DWORD byteCount = SizeofResource(module, resource);
    HGLOBAL loaded = LoadResource(module, resource);
    const void* fontBytes = loaded ? LockResource(loaded) : nullptr;
    if (!fontBytes || byteCount == 0)
        return nullptr;

    constexpr float fontSize = 21.0f;

    ImFontConfig config{};
    config.FontDataOwnedByAtlas = false;
    config.PixelSnapH = false;
    config.OversampleH = 3;
    config.OversampleV = 2;
    config.SizePixels = fontSize;
    config.Name[0] = '\0';
    strcpy_s(config.Name, IM_ARRAYSIZE(config.Name), "minecraft");

    return io.Fonts->AddFontFromMemoryTTF(
        const_cast<void*>(fontBytes),
        static_cast<int>(byteCount),
        fontSize,
        &config,
        io.Fonts->GetGlyphRangesCyrillic());
}

HWND hwnd = nullptr;
RECT rc{};
int WIDTH = 680;
int HEIGHT = 390;

enum class WindowAnimState
{
    Opening,
    Idle,
    Closing,
    Minimizing
};

static WindowAnimState g_windowAnimState = WindowAnimState::Idle;
static float g_windowAnimElapsed = 0.0f;
static int g_windowBaseX = 0;
static int g_windowBaseY = 0;
static bool g_windowIsMinimized = false;
static bool g_windowIsHiddenByTray = false;
static bool g_firstFrame = true;
static bool g_ignoreNextShellHook = false;
static bool g_ignoreNextDeactivate = false;
static bool g_isAnimatingMinimize = false;
static bool g_isClosing = false;
static bool g_pendingMinimizeAfterAnim = false;
static bool g_restoreRequested = false;
static bool g_skipNextMinimizeHook = false;

static constexpr UINT WM_APP_FINISH_WINDOW_ANIM = WM_APP + 0x51;
static constexpr UINT WM_APP_FINISH_MINIMIZE_ANIM = WM_APP + 0x52;
static constexpr UINT WM_TRAYICON = WM_APP + 0x100;
static UINT WM_SHELLHOOK = 0;
static NOTIFYICONDATAW g_nid{};

namespace
{
    constexpr ImU32 COL_PANEL = IM_COL32(9, 9, 11, 255);
    constexpr ImU32 COL_SURFACE = IM_COL32(25, 25, 28, 255);
    constexpr ImU32 COL_SURFACE_HOVER = IM_COL32(39, 36, 45, 255);
    constexpr ImU32 COL_BORDER = IM_COL32(55, 53, 61, 255);
    constexpr ImU32 COL_TEXT = IM_COL32(242, 241, 245, 255);
    constexpr ImU32 COL_MUTED = IM_COL32(142, 140, 149, 255);
    constexpr ImU32 COL_ACCENT = IM_COL32(143, 91, 206, 255);

    bool g_smoothAnimations = true;
    float g_pageFade = 1.f;
    int g_lastPage = -1;

    const char* UiText(const char* english, const char*)
    {
        return english;
    }

    float AnimateValue(const char* key, float target, float speed = 12.f)
    {
        ImGuiStorage* storage = ImGui::GetStateStorage();
        float* value = storage->GetFloatRef(ImGui::GetID(key), target);
        const float dt = ImGui::GetIO().DeltaTime;
        if (!g_smoothAnimations)
            *value = target;
        else
            *value = ImLerp(*value, target, std::clamp(dt * speed, 0.f, 1.f));
        return *value;
    }

    void UpdateWindowRegion(HWND window, int width, int height)
    {
        if (!window || !IsWindow(window)) return;

        const DWM_WINDOW_CORNER_PREFERENCE pref = DWMWCP_ROUND;
        DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));

        if (width > 0 && height > 0)
        {
            HRGN rgn = CreateRoundRectRgn(0, 0, width + 1, height + 1, 32, 32);
            SetWindowRgn(window, rgn, FALSE);
        }
    }

    void ResizeLoaderWindow(int width, int height)
    {
        if (!hwnd || !IsWindow(hwnd))
            return;

        RECT windowRect{};
        int x = 0;
        int y = 0;

        if (GetWindowRect(hwnd, &windowRect))
        {
            x = windowRect.left;
            y = windowRect.top;
        }

        WIDTH = width;
        HEIGHT = height;

        SetWindowPos(
            hwnd,
            nullptr,
            x,
            y,
            WIDTH,
            HEIGHT,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED
        );
    }

    void StartWindowAnimation(WindowAnimState state)
    {
        if (!hwnd || !IsWindow(hwnd))
            return;

        if (g_isClosing)
            return;

        if (g_windowAnimState == WindowAnimState::Closing)
            return;

        if (g_windowAnimState == WindowAnimState::Minimizing && state == WindowAnimState::Minimizing)
            return;
        if (g_windowAnimState == WindowAnimState::Opening && state == WindowAnimState::Opening)
            return;

        if (g_windowAnimState == WindowAnimState::Minimizing && state == WindowAnimState::Opening)
        {
            g_isAnimatingMinimize = false;
            g_pendingMinimizeAfterAnim = false;
            g_windowAnimState = WindowAnimState::Idle;
            SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
            SetWindowPos(hwnd, nullptr, g_windowBaseX, g_windowBaseY, 0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        if (g_windowAnimState == WindowAnimState::Idle)
        {
            RECT windowRect{};
            if (GetWindowRect(hwnd, &windowRect))
            {
                g_windowBaseX = windowRect.left;
                g_windowBaseY = windowRect.top;
            }
        }

        if (state == WindowAnimState::Opening)
        {
            g_windowIsMinimized = false;
            g_windowIsHiddenByTray = false;
            g_pendingMinimizeAfterAnim = false;
            g_isAnimatingMinimize = false;
            g_ignoreNextShellHook = false;
            g_restoreRequested = false;
            g_skipNextMinimizeHook = false;
            SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 0, LWA_ALPHA);
            SetWindowPos(hwnd, nullptr, g_windowBaseX, g_windowBaseY + 12, 0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        else if (state == WindowAnimState::Minimizing)
        {
            g_isAnimatingMinimize = true;
            g_pendingMinimizeAfterAnim = true;
            SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
        }
        else if (state == WindowAnimState::Closing)
        {
            g_isClosing = true;
            SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
        }

        g_windowAnimElapsed = 0.0f;
        g_windowAnimState = state;
    }

    void UpdateWindowAnimation(float deltaTime)
    {
        if (!hwnd || !IsWindow(hwnd) || g_windowAnimState == WindowAnimState::Idle)
            return;

        constexpr float animationDuration = 0.20f;
        g_windowAnimElapsed = (std::min)(g_windowAnimElapsed + (std::max)(deltaTime, 0.0f), animationDuration);

        const float t = g_windowAnimElapsed / animationDuration;
        const float eased = t * t * (3.0f - 2.0f * t);

        if (g_windowAnimState == WindowAnimState::Opening)
        {
            const BYTE alpha = static_cast<BYTE>(255.0f * eased);
            const int yOffset = static_cast<int>((1.0f - eased) * 12.0f);
            SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), alpha, LWA_ALPHA);
            SetWindowPos(hwnd, nullptr, g_windowBaseX, g_windowBaseY + yOffset, 0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

            if (t >= 1.0f)
            {
                SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
                SetWindowPos(hwnd, nullptr, g_windowBaseX, g_windowBaseY, 0, 0,
                    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                g_windowAnimState = WindowAnimState::Idle;
            }
            return;
        }

        const BYTE alpha = static_cast<BYTE>(255.0f * (1.0f - eased));
        const int yOffset = static_cast<int>(eased * 14.0f);
        SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), alpha, LWA_ALPHA);
        SetWindowPos(hwnd, nullptr, g_windowBaseX, g_windowBaseY + yOffset, 0, 0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

        if (t < 1.0f) return;

        // ИСПРАВЛЕНИЕ: не возвращаем окно в базовую позицию и не сбрасываем альфу
        // перед DestroyWindow / SW_MINIMIZE — иначе виден "прыжок" окна назад.
        if (g_windowAnimState == WindowAnimState::Closing)
        {
            g_windowAnimState = WindowAnimState::Idle;
            PostMessageW(hwnd, WM_APP_FINISH_WINDOW_ANIM, 0, 0);
        }
        else if (g_windowAnimState == WindowAnimState::Minimizing)
        {
            g_windowAnimState = WindowAnimState::Idle;
            g_isAnimatingMinimize = false;
            PostMessageW(hwnd, WM_APP_FINISH_MINIMIZE_ANIM, 0, 0);
        }
    }

    void DrawBlackAtmosphere(ImDrawList* draw)
    {
        if (!draw) return;
        const ImVec2 windowPos = ImGui::GetWindowPos();
        const ImVec2 windowMax(windowPos.x + WIDTH, windowPos.y + HEIGHT);
        const float time = (float)ImGui::GetTime();

        draw->PushClipRect(windowPos, windowMax, true);

        draw->AddRectFilledMultiColor(windowPos, windowMax,
            IM_COL32(10, 10, 17, 34), IM_COL32(39, 24, 58, 52),
            IM_COL32(15, 19, 39, 64), IM_COL32(43, 19, 57, 55));

        const ImVec2 lowerMin(windowPos.x, windowPos.y + HEIGHT * 0.46f);
        draw->AddRectFilledMultiColor(lowerMin, windowMax,
            IM_COL32(49, 23, 69, 0), IM_COL32(31, 30, 70, 0),
            IM_COL32(27, 40, 78, 52), IM_COL32(91, 39, 103, 76));

        const ImVec2 upperRightMin(windowPos.x + WIDTH * 0.46f, windowPos.y);
        const ImVec2 upperRightMax(windowMax.x, windowPos.y + HEIGHT * 0.70f);
        draw->AddRectFilledMultiColor(upperRightMin, upperRightMax,
            IM_COL32(27, 19, 47, 0), IM_COL32(83, 53, 119, 43),
            IM_COL32(35, 33, 72, 0), IM_COL32(27, 21, 48, 0));

        if (g_smoothAnimations)
        {
            const float travelRange = (float)(WIDTH + HEIGHT * 2);
            const float travel = std::fmod(time * 13.f, travelRange);
            for (int i = 0; i < 4; ++i)
            {
                const float offset = std::fmod(travel + i * 185.f, travelRange) - HEIGHT;
                const ImVec2 lineBottom(windowPos.x + offset, windowMax.y + 8.f);
                const ImVec2 lineTop(lineBottom.x + HEIGHT * 0.62f, windowPos.y - 8.f);
                draw->AddLine(lineBottom, lineTop, IM_COL32(139, 103, 191, 6), 7.f);
                draw->AddLine(lineBottom, lineTop, IM_COL32(177, 145, 218, 13), 1.f);
            }

            const float usableW = static_cast<float>((std::max)(1, WIDTH - 44));
            const float usableH = static_cast<float>((std::max)(1, HEIGHT - 44));
            for (int i = 0; i < 6; ++i)
            {
                const float seed = (float)i;
                const float x = windowPos.x + 22.f + std::fmod(seed * 83.7f + std::sin(time * 0.18f + seed) * 13.f + usableW * 100.f, usableW);
                const float y = windowPos.y + 22.f + std::fmod(seed * 47.3f - time * (2.2f + (float)(i % 3)) + usableH * 100.f, usableH);
                const float pulse = 0.5f + 0.5f * std::sin(time * 0.9f + seed * 1.7f);
                const float size = 1.f + pulse * 0.65f;
                const ImVec2 diamond[] = {
                    ImVec2(x, y - size), ImVec2(x + size, y),
                    ImVec2(x, y + size), ImVec2(x - size, y)
                };
                draw->AddConvexPolyFilled(diamond, 4, IM_COL32(190, 163, 225, 15 + (int)(12.f * pulse)));
            }

            const float edgePulse = 0.5f + 0.5f * std::sin(time * 0.65f);
            draw->AddLine(ImVec2(windowPos.x + 20.f, windowPos.y + 1.f),
                ImVec2(windowPos.x + WIDTH - 20.f, windowPos.y + 1.f),
                IM_COL32(145, 111, 190, 10 + (int)(8.f * edgePulse)), 1.f);
        }
        draw->PopClipRect();
    }

    void AddText(ImDrawList* draw, ImFont* font, float size, ImVec2 pos, ImU32 color, const char* text)
    {
        if (draw && font && text) draw->AddText(font, size, pos, color, text);
    }

    void AddTextClipped(ImDrawList* draw, ImFont* font, float size, ImVec2 pos, ImU32 color, const char* text, ImVec2 clipMin, ImVec2 clipMax)
    {
        if (!draw || !font || !text || clipMax.x <= clipMin.x || clipMax.y <= clipMin.y) return;
        draw->PushClipRect(clipMin, clipMax, true);
        draw->AddText(font, size, pos, color, text);
        draw->PopClipRect();
    }

    void AddCenteredText(ImDrawList* draw, ImFont* font, float size, float centerX, float y, ImU32 color, const char* text)
    {
        if (!draw || !font || !text) return;
        const ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        AddText(draw, font, size, ImVec2(centerX - textSize.x * 0.5f, y), color, text);
    }

    bool DrawButton(const char* id, const char* label, float x, float y, float width, float height, bool playButton = false, bool loading = false)
    {
        ImGui::SetCursorPos(ImVec2(x, y));
        const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, height));
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 pMin = ImGui::GetItemRectMin();
        const ImVec2 pMax = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();

        const float hover = AnimateValue((std::string("button_") + id).c_str(), hovered ? 1.f : 0.f, 10.f);
        const float time = (float)ImGui::GetTime();
        const float pulse = 0.5f + 0.5f * std::sin(time * 1.35f);
        const float rounding = height * 0.5f;

        const ImVec4 normal = playButton ? ImVec4(32.f / 255.f, 29.f / 255.f, 36.f / 255.f, 1.f) : ImVec4(24.f / 255.f, 23.f / 255.f, 27.f / 255.f, 1.f);
        const ImVec4 over = playButton ? ImVec4(65.f / 255.f, 44.f / 255.f, 83.f / 255.f, 1.f) : ImVec4(43.f / 255.f, 35.f / 255.f, 51.f / 255.f, 1.f);
        const ImVec4 fillColor = ImLerp(normal, over, hover);
        const ImU32 fill = ImGui::ColorConvertFloat4ToU32(fillColor);

        if (playButton && !loading) draw->AddRect(ImVec2(pMin.x - 2.f, pMin.y - 2.f), ImVec2(pMax.x + 2.f, pMax.y + 2.f), IM_COL32(151, 83, 216, (int)(18.f + pulse * 22.f + hover * 42.f)), rounding + 2.f, 0, 4.f);
        else if (hover > 0.02f && !loading) draw->AddRect(ImVec2(pMin.x - 1.f, pMin.y - 1.f), ImVec2(pMax.x + 1.f, pMax.y + 1.f), IM_COL32(151, 83, 216, (int)(45.f * hover)), rounding + 1.f, 0, 3.f);

        draw->AddRectFilled(pMin, pMax, fill, rounding);
        const ImU32 outline = loading ? IM_COL32(68, 67, 72, 255) : (playButton ? IM_COL32(151, 99, 197, (int)(155.f + hover * 65.f)) : COL_BORDER);
        draw->AddRect(pMin, pMax, outline, rounding, 0, hovered && !loading ? 1.8f : 1.15f);

        if (playButton && loading)
        {
            const ImVec2 center((pMin.x + pMax.x) * 0.5f, (pMin.y + pMax.y) * 0.5f);
            const float radius = 10.0f;
            const float rotation = (float)ImGui::GetTime() * 3.8f;
            draw->PathClear();
            draw->PathArcTo(center, radius, rotation + 0.78f, rotation + 0.78f + 4.72f, 40);
            draw->PathStroke(IM_COL32(245, 244, 247, 245), false, 2.7f);
            return false;
        }

        float textSizePx = playButton ? 19.5f : 19.f;
        const char* safeLabel = label ? label : "";
        const float iconWidth = playButton ? 12.f : 0.f;
        const float gap = playButton ? 8.f : 0.f;
        ImVec2 textSize = InterSemi->CalcTextSizeA(textSizePx, FLT_MAX, 0.0f, safeLabel);
        const float maxTextWidth = (std::max)(0.f, width - iconWidth - gap - 28.f);
        while (textSize.x > maxTextWidth && textSizePx > 13.f)
        {
            textSizePx -= 0.5f;
            textSize = InterSemi->CalcTextSizeA(textSizePx, FLT_MAX, 0.0f, safeLabel);
        }
        const float groupWidth = (std::min)(width - 20.f, textSize.x + iconWidth + gap);
        const float groupStart = pMin.x + (width - groupWidth) * 0.5f;
        const float textX = groupStart + iconWidth + gap;
        const float textY = pMin.y + (height - textSize.y) * 0.5f;

        if (playButton)
        {
            const float cx = groupStart + 5.5f;
            const float cy = pMin.y + height * 0.5f;
            const ImVec2 triangle[] = {
                ImVec2(cx - 4.f, cy - 5.5f),
                ImVec2(cx + 5.5f, cy),
                ImVec2(cx - 4.f, cy + 5.5f)
            };
            draw->AddConvexPolyFilled(triangle, 3, COL_TEXT);
        }

        if (safeLabel[0])
        {
            AddTextClipped(draw, InterSemi, textSizePx, ImVec2(textX, textY), COL_TEXT, safeLabel, ImVec2(pMin.x + 12.f, pMin.y + 4.f), ImVec2(pMax.x - 12.f, pMax.y - 4.f));
        }
        return clicked;
    }

    bool DrawCloseButton(float x, float y)
    {
        ImGui::SetCursorPos(ImVec2(x, y));
        const bool clicked = ImGui::InvisibleButton("close_window", ImVec2(32.f, 32.f));
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 a = ImGui::GetItemRectMin();
        const ImVec2 b = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(a, b, hovered ? COL_SURFACE_HOVER : COL_SURFACE, 8.f);
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        draw->AddLine(ImVec2(c.x - 5.f, c.y - 5.f), ImVec2(c.x + 5.f, c.y + 5.f), COL_TEXT, 1.8f);
        draw->AddLine(ImVec2(c.x + 5.f, c.y - 5.f), ImVec2(c.x - 5.f, c.y + 5.f), COL_TEXT, 1.8f);
        return clicked;
    }

    bool DrawMinimizeButton(float x, float y)
    {
        ImGui::SetCursorPos(ImVec2(x, y));
        const bool clicked = ImGui::InvisibleButton("minimize_window", ImVec2(32.f, 32.f));
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 a = ImGui::GetItemRectMin();
        const ImVec2 b = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(a, b, hovered ? COL_SURFACE_HOVER : COL_SURFACE, 8.f);
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        draw->AddLine(ImVec2(c.x - 5.f, c.y + 1.f), ImVec2(c.x + 5.f, c.y + 1.f), COL_TEXT, 1.8f);
        return clicked;
    }

    void DrawTF2Icon(ImDrawList* draw, ImVec2 pos, float size, bool highlighted = false)
    {
        const ImVec2 rectMax(pos.x + size, pos.y + size);
        draw->AddRectFilled(pos, rectMax, IM_COL32(20, 17, 25, 255), size * 0.16f);
        if (g_tf2Icon) draw->AddImage((ImTextureID)g_tf2Icon, ImVec2(pos.x + 1.f, pos.y + 1.f), ImVec2(rectMax.x - 1.f, rectMax.y - 1.f));
        else
        {
            draw->AddCircleFilled(ImVec2(pos.x + size * 0.5f, pos.y + size * 0.5f), size * 0.43f, IM_COL32(202, 137, 49, 255), 32);
            draw->AddCircleFilled(ImVec2(pos.x + size * 0.5f, pos.y + size * 0.5f), size * 0.16f, IM_COL32(20, 17, 25, 255), 24);
        }
        const float pulse = g_smoothAnimations ? 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 2.0f) : 0.f;
        draw->AddRect(pos, rectMax, highlighted ? COL_ACCENT : IM_COL32(111, 78, 145, (int)(95.f + pulse * 45.f)), size * 0.16f, 0, highlighted ? 2.f : 1.f);
    }

    void DrawLoginScreen()
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float centerX = WIDTH * 0.5f;
        AddCenteredText(draw, InterBold, 35.f, centerX, 30.f, COL_TEXT, "ELLIPSE");
        if (DrawButton("login_action", UiText("Login", "Войти"), (WIDTH - 250.f) * 0.5f, 140.f, 250.f, 52.f))
        {
            TAB = 1;
            ResizeLoaderWindow(680, 390);
        }
        AddCenteredText(draw, InterSemi, 12.f, centerX, (float)HEIGHT - 28.f, COL_MUTED, "v1.0.0  |  status: idle");
    }

    void DrawSidebar(ImDrawList* draw)
    {
        constexpr float sidebarWidth = 194.f;
        draw->AddLine(ImVec2(sidebarWidth, 0.f), ImVec2(sidebarWidth, (float)HEIGHT), COL_BORDER, 1.f);
        const float time = (float)ImGui::GetTime();
        AddCenteredText(draw, InterSemi, 20.0f, sidebarWidth * 0.5f, 35.f, COL_TEXT, "E L L I P S E");

        constexpr float cardX = 7.f;
        constexpr float cardY = 100.f;
        constexpr float cardWidth = 180.f;
        constexpr float cardHeight = 72.f;

        ImGui::SetCursorPos(ImVec2(cardX, cardY));
        ImGui::InvisibleButton("game_card", ImVec2(cardWidth, cardHeight));
        const bool cardHovered = ImGui::IsItemHovered();
        const ImVec2 cardMin = ImGui::GetItemRectMin();
        const ImVec2 cardMax = ImGui::GetItemRectMax();
        const float cardHover = AnimateValue("game_card_hover", cardHovered ? 1.f : 0.f, 10.f);
        draw->AddRectFilled(cardMin, cardMax, ImGui::ColorConvertFloat4ToU32(ImLerp(ImVec4(25.f / 255.f, 19.f / 255.f, 33.f / 255.f, 1.f), ImVec4(48.f / 255.f, 31.f / 255.f, 64.f / 255.f, 1.f), cardHover)), 13.f);
        draw->AddRect(cardMin, cardMax, IM_COL32(105, 82, 126, (int)(55.f + 55.f * cardHover)), 13.f, 0, 1.1f);

        const float iconPulse = g_smoothAnimations ? 1.f + 0.008f * std::sin(time * 1.6f) : 1.f;
        const float iconSize = 40.f * iconPulse;
        DrawTF2Icon(draw, ImVec2(cardMin.x + 7.f, cardMin.y + (cardHeight - iconSize) * 0.5f), iconSize, cardHovered);

        const float textX = cardMin.x + 54.f;
        const float textRight = cardMax.x - 7.f;
        AddTextClipped(draw, InterSemi, 15.5f, ImVec2(textX, cardMin.y + 20.f), COL_TEXT, "Team", ImVec2(textX, cardMin.y + 5.f), ImVec2(textRight, cardMax.y - 5.f));
        AddTextClipped(draw, InterSemi, 14.5f, ImVec2(textX, cardMin.y + 38.f), COL_TEXT, "Fortress 2", ImVec2(textX, cardMin.y + 5.f), ImVec2(textRight, cardMax.y - 5.f));

        {
            constexpr float tileSize = 40.f;
            constexpr float iconBaseSize = 28.f;
            const ImVec2 windowPos = ImGui::GetWindowPos();
            const ImVec2 tileMin(windowPos.x + 10.f, windowPos.y + HEIGHT - 50.f);
            const ImVec2 tileMax(tileMin.x + tileSize, tileMin.y + tileSize);

            ImGui::SetCursorScreenPos(tileMin);
            const bool clicked = ImGui::InvisibleButton("discord_server_link", ImVec2(tileSize, tileSize));
            const bool hovered = ImGui::IsItemHovered();
            const float hover = AnimateValue("discord_hover_animation", hovered ? 1.f : 0.f, 12.f);
            const float pulse = g_smoothAnimations ? 0.5f + 0.5f * std::sin(time * 2.2f) : 0.5f;
            const ImU32 background = ImGui::ColorConvertFloat4ToU32(ImLerp(ImVec4(29.f / 255.f, 25.f / 255.f, 36.f / 255.f, 1.f), ImVec4(67.f / 255.f, 42.f / 255.f, 91.f / 255.f, 1.f), hover));

            if (hover > 0.01f) for (int i = 3; i >= 1; --i) {
                const float expand = i * 2.f * hover;
                draw->AddRect(ImVec2(tileMin.x - expand, tileMin.y - expand), ImVec2(tileMax.x + expand, tileMax.y + expand), IM_COL32(151, 83, 216, (int)((8.f + pulse * 8.f) * hover)), 10.f + expand, 0, 2.f);
            }
            draw->AddRectFilled(tileMin, tileMax, background, 10.f);
            draw->AddRect(tileMin, tileMax, IM_COL32(151, 99, 197, (int)(65.f + hover * 150.f)), 10.f, 0, 1.f + hover * 0.6f);

            const float discordIconSize = iconBaseSize + hover * 3.f;
            const ImVec2 discordIconMin(tileMin.x + (tileSize - discordIconSize) * 0.5f, tileMin.y + (tileSize - discordIconSize) * 0.5f);
            const ImVec2 discordIconMax(discordIconMin.x + discordIconSize, discordIconMin.y + discordIconSize);
            if (g_discordIcon) draw->AddImage((ImTextureID)g_discordIcon, discordIconMin, discordIconMax);

            if (hovered) ImGui::SetTooltip("Open Discord server");
            if (clicked) ShellExecuteW(nullptr, L"open", L"Твоя ссылка дискорд, Your Discord link", nullptr, nullptr, SW_SHOWNORMAL);
        }

        {
            constexpr float tileSize = 40.f;
            const ImVec2 windowPos = ImGui::GetWindowPos();
            const ImVec2 tileMin(windowPos.x + 60.f, windowPos.y + HEIGHT - 50.f);
            const ImVec2 tileMax(tileMin.x + tileSize, tileMin.y + tileSize);

            ImGui::SetCursorScreenPos(tileMin);
            const bool clicked = ImGui::InvisibleButton("info_credits_link", ImVec2(tileSize, tileSize));
            const bool hovered = ImGui::IsItemHovered();
            const float hover = AnimateValue("info_hover_animation", hovered ? 1.f : 0.f, 12.f);
            const ImU32 background = ImGui::ColorConvertFloat4ToU32(ImLerp(ImVec4(29.f / 255.f, 25.f / 255.f, 36.f / 255.f, 1.f), ImVec4(67.f / 255.f, 42.f / 255.f, 91.f / 255.f, 1.f), hover));
            draw->AddRectFilled(tileMin, tileMax, background, 10.f);
            draw->AddRect(tileMin, tileMax, IM_COL32(151, 99, 197, (int)(65.f + hover * 150.f)), 10.f, 0, 1.f + hover * 0.6f);

            const ImVec2 center = ImVec2((tileMin.x + tileMax.x) * 0.5f, (tileMin.y + tileMax.y) * 0.5f);
            const ImU32 iconColor = ImGui::ColorConvertFloat4ToU32(ImLerp(ImVec4(0.7f, 0.7f, 0.7f, 1.f), ImVec4(1.f, 1.f, 1.f, 1.f), hover));
            draw->AddCircle(center, 10.f, iconColor, 32, 2.f);
            draw->AddCircleFilled(ImVec2(center.x, center.y - 4.f), 1.5f, iconColor, 16);
            draw->AddLine(ImVec2(center.x, center.y - 0.5f), ImVec2(center.x, center.y + 5.f), iconColor, 2.5f);

            if (hovered)
                ImGui::SetTooltip("Credits & Info");
            if (clicked)
            {
                g_ignoreNextDeactivate = true;
                g_ignoreNextShellHook = true;
                MessageBoxW(hwnd, L"=== Developers ===\n\nDeveloper: Alistin\nAssistant: CFG\ngatopotato: lyubitel' al'tushek", L"Credits", MB_OK | MB_ICONINFORMATION);
                g_ignoreNextDeactivate = true;
                g_ignoreNextShellHook = true;
                SetForegroundWindow(hwnd);
            }
        }
    }

    void DrawMainScreen(bool isInjecting)
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        DrawSidebar(draw);
        constexpr float rightX = 204.f;
        constexpr float rightMargin = 14.f;
        const float rightWidth = (std::max)(0.f, (float)WIDTH - rightX - rightMargin);

        AddTextClipped(draw, InterBold, 26.f, ImVec2(rightX + 6.f, 12.f), COL_TEXT, "Team Fortress 2", ImVec2(rightX + 6.f, 6.f), ImVec2(rightX + rightWidth, 58.f));

        const float logY = 68.f;
        const float buttonY = (float)HEIGHT - 70.f;
        const float logH = (std::max)(80.f, buttonY - logY - 12.f);
        const ImVec2 logMin(rightX, logY);
        const ImVec2 logMax(rightX + rightWidth, logY + logH);
        draw->AddRectFilled(logMin, logMax, COL_PANEL, 13.f);
        draw->AddRect(logMin, logMax, COL_BORDER, 13.f, 0, 1.2f);

        const char* status = isInjecting ? "Injecting..." : "Ready to inject.";
        AddTextClipped(draw, InterSemi, 17.f, ImVec2(rightX + 18.f, logY + 17.f), isInjecting ? COL_MUTED : COL_TEXT, status, ImVec2(logMin.x + 10.f, logMin.y + 8.f), ImVec2(logMax.x - 10.f, logMax.y - 8.f));

        if (isInjecting) DrawButton("inject_spinner", "", rightX, buttonY, rightWidth, 52.f, true, true);
        else if (DrawButton("play_action", UiText("Play", "Играть"), rightX, buttonY, rightWidth, 52.f, true))
        {
            g_injectResult = 0;
            injectionFinished = false;
            progress = 0.f;
            std::thread([] { g_injectResult = RunInjection() ? 1 : -1; }).detach();
            TAB = 2;
        }
    }
}

int main(int, char**)
{
    WIDTH = 680;
    HEIGHT = 390;
    TAB = 1;

    ::ShowWindow(::GetConsoleWindow(), SW_HIDE);
    g_rng.seed(std::random_device{}());
    g_statusText = GetRandomStatus();

    if (!RunProtectionAndNotify()) return 1;

    WM_SHELLHOOK = RegisterWindowMessageW(L"SHELLHOOK");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hIcon = static_cast<HICON>(LoadImageW(wc.hInstance, MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR | LR_SHARED));
    wc.hIconSm = static_cast<HICON>(LoadImageW(wc.hInstance, MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED));
    wc.lpszClassName = L"Ellipse Loader";

    if (!::RegisterClassExW(&wc)) return 1;

    hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_APPWINDOW,
        wc.lpszClassName, L"Ellipse Loader",
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        (GetSystemMetrics(SM_CXSCREEN) / 2) - (WIDTH / 2),
        (GetSystemMetrics(SM_CYSCREEN) / 2) - (HEIGHT / 2),
        WIDTH, HEIGHT, nullptr, nullptr, wc.hInstance, nullptr);

    if (!hwnd)
    {
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    RegisterShellHookWindow(hwnd);

    RECT initialWindowRect{};
    if (GetWindowRect(hwnd, &initialWindowRect))
    {
        g_windowBaseX = initialWindowRect.left;
        g_windowBaseY = initialWindowRect.top;
    }

    MARGINS margins = { -1 };
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    UpdateWindowRegion(hwnd, WIDTH, HEIGHT);
    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 0, LWA_ALPHA);

    GetWindowRect(hwnd, &rc);

    if (!CreateDeviceD3D(hwnd))
    {
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    UpdateWindowRegion(hwnd, WIDTH, HEIGHT);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_UPDATENOW);

    g_ignoreNextDeactivate = true;
    g_ignoreNextShellHook = true;

    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = wc.hIcon;
    wcscpy_s(g_nid.szTip, L"Ellipse Loader");
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(0.f, 0.f);
    style.WindowRounding = 16.f;
    style.ChildRounding = 13.f;
    style.FrameRounding = 10.f;
    style.WindowBorderSize = 0.f;
    style.FramePadding = ImVec2(10.f, 8.f);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.025f, 0.025f, 0.03f, 0.985f);
    style.Colors[ImGuiCol_Border] = ImVec4(0.22f, 0.21f, 0.24f, 1.0f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.09f, 0.085f, 0.10f, 1.0f);
    style.Colors[ImGuiCol_Text] = ImVec4(0.94f, 0.94f, 0.94f, 1.0f);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    g_imguiDx11Ready = true;
    CreateTF2IconTexture();
    CreateDiscordIconTexture();

    MinecraftFont = LoadEmbeddedMinecraftFont(io);
    if (!MinecraftFont)
    {
        ImFontConfig externalConfig{};
        externalConfig.PixelSnapH = false;
        externalConfig.OversampleH = 3;
        externalConfig.OversampleV = 2;
        MinecraftFont = io.Fonts->AddFontFromFileTTF("minecraft.ttf", 21.0f, &externalConfig, io.Fonts->GetGlyphRangesCyrillic());
    }

    if (MinecraftFont)
    {
        InterSemi = MinecraftFont;
        InterBold = MinecraftFont;
    }
    else
    {
        InterSemi = io.Fonts->AddFontFromMemoryTTF(Inter_Semibold_m, sizeof(Inter_Semibold_m), 21.0f);
        InterBold = io.Fonts->AddFontFromMemoryTTF(Inter_Bold_m, sizeof(Inter_Bold_m), 28.0f);
        const int answer = MessageBoxW(hwnd, L"The built-in minecraft font resource was not found, and minecraft.ttf is not beside the EXE.\n\nThe loader will use its built-in Inter font. You can add minecraft.ttf beside the EXE and restart.\n\nOpen the minecraft font download page?", L"Ellipse Loader - minecraft font", MB_YESNO | MB_ICONINFORMATION);
        if (answer == IDYES) ShellExecuteW(nullptr, L"open", L"https://www.curseforge.com/minecraft/texture-packs/minecraft-font", nullptr, nullptr, SW_SHOWNORMAL);
    }

    g_isClosing = false;
    g_pendingMinimizeAfterAnim = false;
    g_windowIsMinimized = false;
    g_windowIsHiddenByTray = false;
    g_isAnimatingMinimize = false;
    g_restoreRequested = false;
    g_skipNextMinimizeHook = false;
    g_ignoreNextShellHook = false;
    g_ignoreNextDeactivate = false;
    g_windowAnimElapsed = 0.0f;
    g_windowAnimState = WindowAnimState::Idle;

    StartWindowAnimation(WindowAnimState::Opening);

    bool done = false;
    while (!done)
    {
        MSG msg{};
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE))
        {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        if (g_windowIsHiddenByTray && !IsWindowVisible(hwnd))
        {
            WaitMessage();
            continue;
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        float deltaTime = ImGui::GetIO().DeltaTime;
        if (g_firstFrame || deltaTime <= 0.0f || deltaTime > 0.5f)
        {
            deltaTime = 1.0f / 60.0f;
            g_firstFrame = false;
        }
        UpdateWindowAnimation(deltaTime);

        gui::begin("Ellipse Loader");
        {
            gui::Blur(hwnd);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            DrawBlackAtmosphere(draw);

            const ImVec2 windowPos = ImGui::GetWindowPos();
            draw->AddRect(windowPos, ImVec2(windowPos.x + WIDTH, windowPos.y + HEIGHT), COL_BORDER, 16.f, 0, 1.0f);

            if (DrawMinimizeButton((float)WIDTH - 82.f, 10.f))
            {
                if (g_windowAnimState == WindowAnimState::Idle)
                {
                    g_ignoreNextShellHook = true;
                    StartWindowAnimation(WindowAnimState::Minimizing);
                }
            }

            if (DrawCloseButton((float)WIDTH - 44.f, 10.f))
                PostMessageW(hwnd, WM_CLOSE, 0, 0);

            if (TAB == 0)
            {
                DrawLoginScreen();
            }
            else
            {
                if (TAB == 2)
                {
                    const int result = g_injectResult.load();
                    if (result == 1)
                    {
                        injectionFinished = true;
                        g_injectResult = 0;
                    }
                    else if (result == -1)
                    {
                        MessageBoxW(hwnd, L"Injection failed. Check console.", L"Error", MB_ICONERROR);
                        g_injectResult = 0;
                        injectionFinished = false;
                        progress = 0.f;
                        TAB = 1;
                    }

                    if (injectionFinished)
                    {
                        progress += ImGui::GetIO().DeltaTime;
                        if (progress >= 0.55f)
                            PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                }
                DrawMainScreen(TAB == 2);
            }

            if (g_lastPage != TAB)
            {
                g_lastPage = TAB;
                g_pageFade = 0.f;
            }
            if (g_smoothAnimations)
                g_pageFade = (std::min)(1.f, g_pageFade + ImGui::GetIO().DeltaTime * 4.5f);
            else
                g_pageFade = 1.f;

            if (g_pageFade < 1.f)
            {
                const ImVec2 fadeMin = ImGui::GetWindowPos();
                const ImVec2 fadeMax(fadeMin.x + WIDTH, fadeMin.y + HEIGHT);
                draw->AddRectFilled(fadeMin, fadeMax, IM_COL32(0, 0, 0, (int)((1.f - g_pageFade) * 210.f)), 13.f);
            }
        }
        ImGui::End();

        ImGui::Render();
        const float clear_color_with_alpha[4] = { 0.f, 0.f, 0.f, 0.f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color_with_alpha);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        const HRESULT presentResult = g_pSwapChain->Present(1, 0);
        if (presentResult == DXGI_ERROR_DEVICE_REMOVED || presentResult == DXGI_ERROR_DEVICE_RESET || presentResult == DXGI_ERROR_DEVICE_HUNG)
        {
            if (!RecreateDeviceD3D(hwnd))
                done = true;
        }
    }

    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    if (g_imguiDx11Ready)
    {
        ImGui_ImplDX11_Shutdown();
        g_imguiDx11Ready = false;
    }
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    if (hwnd && IsWindow(hwnd))
        ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return 0;
}

bool CreateDeviceD3D(HWND hWnd)
{
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };

    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (FAILED(res)) return false;

    CreateRenderTarget();
    return g_mainRenderTargetView != nullptr;
}

bool CreateTF2IconTexture()
{
    if (!g_pd3dDevice) return false;
    ID3D11ShaderResourceView* newTexture = nullptr;
    const HRESULT hr = D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, tf2_avatar_p, tf2_avatar_p_len, nullptr, nullptr, &newTexture, nullptr);
    if (FAILED(hr) || !newTexture) return false;
    if (g_tf2Icon) g_tf2Icon->Release();
    g_tf2Icon = newTexture;
    return true;
}

bool CreateDiscordIconTexture()
{
    if (!g_pd3dDevice) return false;
    ID3D11ShaderResourceView* newTexture = nullptr;
    const HRESULT hr = D3DX11CreateShaderResourceViewFromMemory(g_pd3dDevice, discord_p, static_cast<SIZE_T>(sizeof(discord_p)), nullptr, nullptr, &newTexture, nullptr);
    if (FAILED(hr) || !newTexture) return false;
    if (g_discordIcon) g_discordIcon->Release();
    g_discordIcon = newTexture;
    return true;
}

bool RecreateDeviceD3D(HWND hWnd)
{
    if (g_imguiDx11Ready)
    {
        ImGui_ImplDX11_Shutdown();
        g_imguiDx11Ready = false;
    }
    CleanupDeviceD3D();
    if (!CreateDeviceD3D(hWnd)) return false;
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    g_imguiDx11Ready = true;
    CreateTF2IconTexture();
    CreateDiscordIconTexture();
    return g_mainRenderTargetView != nullptr;
}

void CleanupDeviceD3D()
{
    if (g_tf2Icon) { g_tf2Icon->Release(); g_tf2Icon = nullptr; }
    if (g_discordIcon) { g_discordIcon->Release(); g_discordIcon = nullptr; }
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

void CreateRenderTarget()
{
    if (!g_pSwapChain || !g_pd3dDevice) return;
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (FAILED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) || !pBackBuffer) return;
    const HRESULT result = g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();
    if (FAILED(result)) g_mainRenderTargetView = nullptr;
}

void CleanupRenderTarget()
{
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;

    if (WM_SHELLHOOK && msg == WM_SHELLHOOK)
    {
        if (hwnd != (HWND)lParam)
            return 0;

        if (wParam != HSHELL_RUDEAPPACTIVATED
            && wParam != HSHELL_WINDOWACTIVATED
            && wParam != HSHELL_FLASH)
            return 0;

        if (g_skipNextMinimizeHook)
        {
            g_skipNextMinimizeHook = false;
            return 0;
        }

        if (IsIconic(hwnd))
        {
            g_windowIsMinimized = false;
            g_isAnimatingMinimize = false;
            g_pendingMinimizeAfterAnim = false;
            g_ignoreNextShellHook = false;
            g_restoreRequested = false;

            if (g_windowAnimState == WindowAnimState::Minimizing)
                g_windowAnimState = WindowAnimState::Idle;

            if (!g_isClosing)
            {
                g_restoreRequested = true;
                ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
                StartWindowAnimation(WindowAnimState::Opening);
            }
            return 0;
        }

        g_ignoreNextShellHook = false;
        return 0;
    }

    switch (msg)
    {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
        {
            if (!g_isAnimatingMinimize)
                g_windowIsMinimized = true;
            return 0;
        }
        if (wParam == SIZE_RESTORED)
        {
            UpdateWindowRegion(hwnd, WIDTH, HEIGHT);

            if (g_windowIsMinimized || IsIconic(hwnd) || g_windowAnimState == WindowAnimState::Minimizing)
            {
                g_windowIsMinimized = false;
                g_isAnimatingMinimize = false;
                g_pendingMinimizeAfterAnim = false;
                g_ignoreNextShellHook = false;

                if (g_windowAnimState != WindowAnimState::Opening && !g_isClosing)
                {
                    g_windowAnimState = WindowAnimState::Idle;
                    if (!g_restoreRequested)
                    {
                        g_restoreRequested = true;
                        StartWindowAnimation(WindowAnimState::Opening);
                    }
                }
            }
        }
        if (LOWORD(lParam) == 0 || HIWORD(lParam) == 0) return 0;

        UpdateWindowRegion(hwnd, LOWORD(lParam), HIWORD(lParam));

        if (g_pSwapChain && g_pd3dDevice && g_pd3dDeviceContext)
        {
            CleanupRenderTarget();
            const HRESULT resizeResult = g_pSwapChain->ResizeBuffers(0, (UINT)LOWORD(lParam), (UINT)HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
            if (SUCCEEDED(resizeResult)) CreateRenderTarget();
        }
        return 0;

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_ACTIVE || LOWORD(wParam) == WA_CLICKACTIVE)
        {
            g_ignoreNextDeactivate = false;
            g_ignoreNextShellHook = false;
        }
        break;

    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_MINIMIZE)
        {
            if (!IsIconic(hWnd) && g_windowAnimState == WindowAnimState::Idle && !g_isClosing)
            {
                g_ignoreNextShellHook = true;
                StartWindowAnimation(WindowAnimState::Minimizing);
            }
            return 0;
        }

        if ((wParam & 0xfff0) == SC_RESTORE)
        {
            g_windowIsMinimized = false;
            g_ignoreNextShellHook = false;
            g_restoreRequested = false;

            if (IsIconic(hWnd))
                ShowWindow(hWnd, SW_RESTORE);

            if (g_windowAnimState == WindowAnimState::Idle && !g_isClosing)
                StartWindowAnimation(WindowAnimState::Opening);
            return 0;
        }

        if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
        break;

    case WM_TRAYICON:
        if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK)
        {
            const bool bIsVisible = IsWindowVisible(hwnd) != FALSE;
            const bool bIsMinimized = IsIconic(hwnd) != FALSE;

            if (!bIsVisible || bIsMinimized)
            {
                g_windowIsHiddenByTray = false;
                g_windowIsMinimized = false;
                g_ignoreNextShellHook = false;
                g_restoreRequested = false;

                if (!bIsVisible)
                    ShowWindow(hwnd, SW_SHOW);

                if (bIsMinimized)
                    ShowWindow(hwnd, SW_RESTORE);

                StartWindowAnimation(WindowAnimState::Opening);
                SetForegroundWindow(hwnd);
            }
            else
            {
                if (g_windowAnimState == WindowAnimState::Idle && !g_isClosing)
                {
                    g_windowIsHiddenByTray = true;
                    g_ignoreNextShellHook = false;
                    ShowWindow(hwnd, SW_HIDE);
                }
            }
        }
        return 0;

    case WM_CLOSE:
        if (g_isClosing)
            return 0;

        if (g_windowIsMinimized || IsIconic(hWnd))
        {
            g_windowIsMinimized = false;
            ShowWindow(hWnd, SW_RESTORE);
        }
        if (g_windowAnimState == WindowAnimState::Idle
            || g_windowAnimState == WindowAnimState::Minimizing)
        {
            g_isAnimatingMinimize = false;
            g_pendingMinimizeAfterAnim = false;
            StartWindowAnimation(WindowAnimState::Closing);
        }
        return 0;

    case WM_APP_FINISH_WINDOW_ANIM:
        ::DestroyWindow(hWnd);
        return 0;

    case WM_APP_FINISH_MINIMIZE_ANIM:
        g_windowIsMinimized = true;
        g_isAnimatingMinimize = false;
        g_pendingMinimizeAfterAnim = false;
        g_ignoreNextShellHook = false;
        g_restoreRequested = false;
        if (!IsIconic(hWnd))
        {
            g_skipNextMinimizeHook = true;
            ShowWindow(hWnd, SW_MINIMIZE);
        }
        return 0;

    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        ::PostQuitMessage(0);
        return 0;
    }

    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}
