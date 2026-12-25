#pragma once

#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <string>

namespace startup {
using Microsoft::WRL::ComPtr;

// The shortcut itself is the setting. Re-read it when opening the menu
// and before changing it so a different shortcut is never overwritten.
struct Shortcut {
    std::wstring path;
    std::wstring executable;

    HRESULT locate() {
        PWSTR folder = nullptr;
        HRESULT hr = SHGetKnownFolderPath(FOLDERID_Startup, KF_FLAG_CREATE, nullptr, &folder);
        if (FAILED(hr)) return hr;
        path = std::wstring(folder) + L"\\Earshift.lnk";
        CoTaskMemFree(folder);
        WCHAR module[MAX_PATH];
        DWORD size = GetModuleFileNameW(nullptr, module, ARRAYSIZE(module));
        if (!size || size >= ARRAYSIZE(module)) return HRESULT_FROM_WIN32(GetLastError());
        executable = module;
        return S_OK;
    }

    HRESULT enabled(bool &active) const {
        active = false;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            DWORD error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(error);
        }
        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> file;
        HRESULT hr = create(link, file);
        if (FAILED(hr)) return hr;
        if (FAILED(hr = file->Load(path.c_str(), STGM_READ))) return hr;
        WCHAR target[MAX_PATH]{}, args[64]{};
        if (FAILED(hr = link->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH))) return hr;
        if (FAILED(hr = link->GetArguments(args, ARRAYSIZE(args)))) return hr;
        if (_wcsicmp(target, executable.c_str()) || wcscmp(args, L"--startup"))
            return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        active = true;
        return S_OK;
    }

    HRESULT set(bool enable) const {
        bool active;
        HRESULT hr = enabled(active);
        if (FAILED(hr) || active == enable) return hr;
        if (!enable) return DeleteFileW(path.c_str()) ? S_OK : HRESULT_FROM_WIN32(GetLastError());

        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> file;
        if (FAILED(hr = create(link, file))) return hr;
        if (FAILED(hr = link->SetPath(executable.c_str()))) return hr;
        if (FAILED(hr = link->SetArguments(L"--startup"))) return hr;
        return file->Save(path.c_str(), TRUE);
    }

private:
    static HRESULT create(ComPtr<IShellLinkW> &link, ComPtr<IPersistFile> &file) {
        HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
        return FAILED(hr) ? hr : link.As(&file);
    }
};
} // namespace startup
