#pragma once
#include <windows.h>
#include <vector>
#include <string>
#include <tlhelp32.h>
#include <fstream>

class Injector {
public:
    // Поиск ID процесса с корректной обработкой хэндлов
    DWORD GetProcId(const wchar_t* procName) {
        DWORD procId = 0;
        HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (hSnap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W procEntry;
            procEntry.dwSize = sizeof(procEntry);
            if (Process32FirstW(hSnap, &procEntry)) {
                do {
                    if (!_wcsicmp(procEntry.szExeFile, procName)) {
                        procId = procEntry.th32ProcessID;
                        break;
                    }
                } while (Process32NextW(hSnap, &procEntry));
            }
            CloseHandle(hSnap);
        }
        return procId;
    }

    // Безопасный классический инжект через LoadLibraryA
    bool ClassicInject(HANDLE hProc, const std::vector<uint8_t>& dllData) {
        if (!hProc || dllData.empty()) return false;

        char tempPath[MAX_PATH];
        if (!GetTempPathA(MAX_PATH, tempPath)) return false;

        // Генерируем уникальное имя файла
        std::string dllPath = std::string(tempPath) + "inject_" + std::to_string(GetTickCount64()) + ".dll";

        // 1. Пишем файл на диск
        std::ofstream outFile(dllPath, std::ios::binary);
        if (!outFile) return false;
        outFile.write(reinterpret_cast<const char*>(dllData.data()), dllData.size());
        outFile.close();

        // 2. Выделяем память в целевом процессе под путь к DLL
        LPVOID pDllPath = VirtualAllocEx(hProc, nullptr, dllPath.length() + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!pDllPath) {
            DeleteFileA(dllPath.c_str());
            return false;
        }

        // 3. Записываем путь в память процесса
        if (!WriteProcessMemory(hProc, pDllPath, dllPath.c_str(), dllPath.length() + 1, nullptr)) {
            VirtualFreeEx(hProc, pDllPath, 0, MEM_RELEASE);
            DeleteFileA(dllPath.c_str());
            return false;
        }

        // 4. Ищем LoadLibraryA. 
        // ВАЖНО: Используем GetModuleHandleA, чтобы получить базовый адрес kernel32.dll в нашем процессе.
        // Так как ASLR в Windows применяет одинаковые смещения для системных DLL во всех процессах одной разрядности,
        // этот адрес будет валиден и в целевом процессе (при условии, что битность совпадает).
        HMODULE hKernel32 = GetModuleHandleA("kernel32.dll");
        if (!hKernel32) {
            VirtualFreeEx(hProc, pDllPath, 0, MEM_RELEASE);
            DeleteFileA(dllPath.c_str());
            return false;
        }

        LPTHREAD_START_ROUTINE pLoadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hKernel32, "LoadLibraryA"));
        if (!pLoadLibrary) {
            VirtualFreeEx(hProc, pDllPath, 0, MEM_RELEASE);
            DeleteFileA(dllPath.c_str());
            return false;
        }

        // 5. Создаем удаленный поток (вызываем LoadLibraryA с переданным путем)
        HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, pLoadLibrary, pDllPath, 0, nullptr);
        if (!hThread) {
            VirtualFreeEx(hProc, pDllPath, 0, MEM_RELEASE);
            DeleteFileA(dllPath.c_str());
            return false;
        }

        // 6. Ждем, пока игра загрузит DLL
        WaitForSingleObject(hThread, INFINITE);
        CloseHandle(hThread);
        VirtualFreeEx(hProc, pDllPath, 0, MEM_RELEASE);

        // 7. Умная очистка файла (вместо тупого Sleep(1000))
        bool deleted = false;
        for (int i = 0; i < 10; ++i) {
            if (DeleteFileA(dllPath.c_str())) {
                deleted = true;
                break;
            }
            Sleep(200); // Ждем 200 мс и пробуем снова
        }

        if (!deleted) {
            // Если игра всё еще держит файл, переименовываем и помечаем на удаление при перезагрузке
            std::string backupPath = dllPath + ".bak";
            if (MoveFileA(dllPath.c_str(), backupPath.c_str())) {
                MoveFileExA(backupPath.c_str(), NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
            else {
                MoveFileExA(dllPath.c_str(), NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
        }

        return true;
    }
};