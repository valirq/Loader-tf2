#pragma once

#define IMGUI_DEFINE_MATH_OPERATORS

#pragma comment(lib, "D3DX11.lib")

// Сначала заголовки Windows SDK
#include <windows.h>
#include <tchar.h>
#include <dwmapi.h>

// Затем DirectX из Windows SDK
#include <dxgi.h>
#include <d3d11.h>

// D3DX11 из June 2010 SDK подключается последним
#include <D3DX11tex.h>

#include <map>
#include <chrono>
#include <cmath>
#include <iostream>
#include <cstddef>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h"

extern ImColor bg;
extern ImColor cbg;
extern ImColor mainColor;
extern ImColor secondColor;
extern ImColor white;
extern ImColor gray;
extern ImColor lblack;

extern ImColor convToInt(ImColor color);

extern HWND hwnd;
extern RECT rc;

extern int WIDTH;
extern int HEIGHT;

static char username[20] = "";
static char password[20] = "";
static char license[20] = "";

static int TAB;
static int subTAB;

static float progress = 0;
static float cumbola = 500;

namespace gui
{
    void pf(ImFont* font);
    void begin(const char* name);
    void setpos(float posX, float posY);
    void child(const char* name, float posX, float posY,
        float sizeX, float sizeY);
    void Blur(HWND hwnd);
    void cend();
    void mw();
}

namespace custom
{
    bool button(const char* name, float posX, float posY,
        float sizeX, float sizeY);

    bool input(const char* name, const char* hint, char buf[],
        size_t buf_size, float posX, float posY, float width,
        ImGuiInputTextFlags womp);

    void text(const char* text, float posX, float posY,
        ImFont* font, float fontSize, ImColor color);

    bool imageButton(ID3D11ShaderResourceView* ptr,
        float posX, float posY, bool active);

    void progressbar(float ptr, float posX, float posY,
        float sizeX, float sizeY);

    bool multicolorButton(const char* label, const char* text,
        float posX, float posY, float width, float height,
        ImColor c1, ImColor c2, ImColor c3, ImColor c4);

    void style();
}