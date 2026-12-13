#include "main.h"

#include <cmath>

DWORD window_flags = ImGuiWindowFlags_NoResize |
ImGuiWindowFlags_NoDecoration |
ImGuiWindowFlags_NoCollapse |
ImGuiWindowFlags_NoTitleBar |
ImGuiWindowFlags_NoScrollWithMouse;

void gui::begin(const char* name)
{
    ImGui::Begin(name, nullptr, window_flags);
    ImGui::SetWindowSize({ static_cast<float>(WIDTH), static_cast<float>(HEIGHT) });

    mw();
}

void gui::pf(ImFont* font)
{
    ImGui::PushFont(font);
}

void gui::mw()
{
    GetWindowRect(hwnd, &rc);

    const ImVec2 windowPos = ImGui::GetWindowPos();
    if (windowPos.x != 0.0f || windowPos.y != 0.0f)
    {
        // MoveWindow expects integer coordinates, while ImGui uses floats.
        // Round explicitly to avoid implicit float-to-int conversion warnings.
        const int targetX = rc.left + static_cast<int>(std::lround(windowPos.x));
        const int targetY = rc.top + static_cast<int>(std::lround(windowPos.y));

        MoveWindow(hwnd, targetX, targetY, WIDTH + 2, HEIGHT + 2, TRUE);
        ImGui::SetWindowPos(ImVec2(0.0f, 0.0f));
    }
}

void gui::setpos(float posX, float posY)
{
    ImGui::SetCursorPos({ posX, posY });
}

void gui::child(const char* name, float posX, float posY, float sizeX, float sizeY)
{
    ImGui::SetCursorPos({ posX, posY });
    ImGui::BeginChild(name, { sizeX, sizeY });
}

void gui::cend()
{
    ImGui::EndChild();
}

void gui::Blur(HWND hwnd)
{
    struct ACCENTPOLICY
    {
        int na;
        int nf;
        int nc;
        int nA;
    };

    struct WINCOMPATTRDATA
    {
        int na;
        PVOID pd;
        ULONG ul;
    };

    const HINSTANCE hm = LoadLibraryW(L"user32.dll");
    if (!hm)
        return;

    using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(HWND, WINCOMPATTRDATA*);

    const auto setWindowCompositionAttribute =
        reinterpret_cast<SetWindowCompositionAttributeFn>(
            GetProcAddress(hm, "SetWindowCompositionAttribute"));

    if (setWindowCompositionAttribute)
    {
        ACCENTPOLICY policy = { 3, 0, 0, 0 };
        WINCOMPATTRDATA data = { 19, &policy, sizeof(ACCENTPOLICY) };
        setWindowCompositionAttribute(hwnd, &data);
    }

    FreeLibrary(hm);
}
