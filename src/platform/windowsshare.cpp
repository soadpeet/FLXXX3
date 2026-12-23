// AI disclaimer: this file was written autonomously by an AI agent (Claude).
// Without Qt headers: their macros and C++/WinRT do not go together.

#include "platform/windowsshare.h"

// The share window is declared only for Windows 10 and newer (FLXXX3 needs Windows 10); the
// rest of the program is compiled for an older version.
#undef _WIN32_WINNT
#undef WINVER
#undef NTDDI_VERSION
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#define NTDDI_VERSION 0x0A000006
#include <windows.h>
#include <shobjidl_core.h>
// after windows.h
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>

#ifdef _MSC_VER
#pragma comment(lib, "windowsapp.lib")
#endif

namespace {

using namespace winrt::Windows::ApplicationModel::DataTransfer;
using namespace winrt::Windows::Storage;

bool s_asked = false;

winrt::fire_and_forget fill(DataRequest request, winrt::hstring path, winrt::hstring title) {
    const auto deferral = request.GetDeferral();
    try {
        request.Data().Properties().Title(title);
        const StorageFile file = co_await StorageFile::GetFileFromPathAsync(path);
        const auto items = winrt::single_threaded_vector<IStorageItem>({file});
        request.Data().SetStorageItems(items);
    } catch (const winrt::hresult_error& e) {
        request.FailWithDisplayText(e.message());
    }
    deferral.Complete();
}

} // namespace

namespace mixxx::platform {

bool showShareWindow(void* window, const wchar_t* filePath, const wchar_t* title) {
    static DataTransferManager s_manager{nullptr};
    static winrt::event_token s_token{};
    s_asked = false;
    try {
        const auto interop = winrt::get_activation_factory<DataTransferManager,
                IDataTransferManagerInterop>();
        const HWND hwnd = static_cast<HWND>(window);
        if (s_manager) {
            s_manager.DataRequested(s_token);
            s_manager = nullptr;
        }
        DataTransferManager manager{nullptr};
        winrt::check_hresult(interop->GetForWindow(
                hwnd, winrt::guid_of<DataTransferManager>(), winrt::put_abi(manager)));
        s_token = manager.DataRequested(
                [path = winrt::hstring(filePath), name = winrt::hstring(title)](
                        const DataTransferManager&, const DataRequestedEventArgs& args) {
                    s_asked = true;
                    fill(args.Request(), path, name);
                });
        s_manager = manager;
        winrt::check_hresult(interop->ShowShareUIForWindow(hwnd));
        return true;
    } catch (const winrt::hresult_error&) {
        return false;
    }
}

bool shareWindowAsked() {
    return s_asked;
}

} // namespace mixxx::platform
