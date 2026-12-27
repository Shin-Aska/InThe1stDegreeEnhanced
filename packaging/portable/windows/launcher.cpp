// SPDX-License-Identifier: GPL-3.0-only
// One native x64 download. The player runs beside its DLLs and GPU helper.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
struct File { int resource; const wchar_t* path; };
#include "payload.inc"

static void unpack(const fs::path& target, int id)
{
    if (fs::is_regular_file(target)) return;
    fs::create_directories(target.parent_path());
    const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    const auto size = SizeofResource(nullptr, resource);
    const auto bytes = LockResource(LoadResource(nullptr, resource));
    if (!size || !bytes) throw std::runtime_error("Missing resource");

    // Each concurrent launch publishes a complete file or uses the winner's copy.
    const auto part = target.wstring() + L".part-" + std::to_wstring(GetCurrentProcessId());
    HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Open failed");
    DWORD written = 0;
    const bool saved = WriteFile(file, bytes, size, &written, nullptr) && written == size;
    const bool closed = CloseHandle(file);
    if (!saved || !closed || !MoveFileW(part.c_str(), target.c_str())) {
        DeleteFileW(part.c_str());
        if (!fs::is_regular_file(target)) throw std::runtime_error("Write failed");
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int) try
{
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
        throw std::runtime_error("No local profile");
    const auto root = fs::path(local) / L"InThe1stDegreeEnhanced" / L"Runtime" / build_id;
    CoTaskMemFree(local);
    for (const auto& file : payload) unpack(root / file.path, file.resource);

    const auto player = root / L"InThe1stDegreeEnhanced.exe";
    std::wstring command = L"\"" + player.wstring() + L"\" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // Preserve the caller's working directory, Unicode arguments and redirected output.
    if (!CreateProcessW(player.c_str(), command.data(), nullptr, nullptr, TRUE, 0,
                        nullptr, nullptr, &startup, &process))
        throw std::runtime_error("Launch failed");
    CloseHandle(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
} catch (const std::exception&) {
    MessageBoxW(nullptr, L"Could not open the game. Check available disk space and write access "
                L"to your Local AppData folder, then try again.",
                L"In the 1st Degree Enhanced", MB_OK | MB_ICONERROR);
    return 1;
}
