// The Windows file picker (see music_picker.h): IFileOpenDialog, the standard Windows open dialog.

#include "music_picker.h"

#include <rex/logging.h>

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>

namespace neon_picker {
namespace {

// Releases a COM interface when it goes out of scope.
template <class T>
struct ComPtr {
  T* p = nullptr;
  ~ComPtr() {
    if (p != nullptr)
      p->Release();
  }
  T** operator&() { return &p; }
  T* operator->() const { return p; }
};

std::filesystem::path PathOf(IShellItem* item) {
  std::filesystem::path path;
  PWSTR name = nullptr;
  if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
    path = name;
    CoTaskMemFree(name);
  }
  return path;
}

}  // namespace

std::vector<std::filesystem::path> PickMusic(void* owner, bool folder) {
  std::vector<std::filesystem::path> chosen;
  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
      REXLOG_ERROR("neon: the Windows file picker is unavailable");
    } else {
      FILEOPENDIALOGOPTIONS options = 0;
      dialog->GetOptions(&options);
      options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
      options |= folder ? FOS_PICKFOLDERS : FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST;
      dialog->SetOptions(options);
      if (folder) {
        dialog->SetTitle(L"Play a music folder in Neon");
      } else {
        const COMDLG_FILTERSPEC types[] = {{L"Music (MP3, WAV, FLAC, OGG)", L"*.mp3;*.wav;*.flac;*.ogg"},
                                           {L"All files", L"*.*"}};
        dialog->SetFileTypes(2, types);
        dialog->SetTitle(L"Play music in Neon");
      }
      if (SUCCEEDED(dialog->Show(static_cast<HWND>(owner)))) {  // fails when cancelled
        ComPtr<IShellItemArray> items;
        DWORD count = 0;
        if (SUCCEEDED(dialog->GetResults(&items)) && SUCCEEDED(items->GetCount(&count))) {
          for (DWORD i = 0; i < count; ++i) {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(items->GetItemAt(i, &item)))
              if (auto path = PathOf(item.p); !path.empty())
                chosen.push_back(std::move(path));
          }
        }
      }
    }
  }
  if (SUCCEEDED(init))
    CoUninitialize();
  return chosen;
}

}  // namespace neon_picker
#else
// macOS (the port): no file picker yet - drop music files / folders on Neon's window instead.
namespace neon_picker {
std::vector<std::filesystem::path> PickMusic(void*, bool) {
  REXLOG_INFO("neon: no file picker on macOS yet - drop music onto the window");
  return {};
}
}  // namespace neon_picker
#endif
