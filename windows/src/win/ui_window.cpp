// PixelMon – eigenes Programmfenster mit eingebetteter WebView2
//
// Die WebView2-Runtime ist auf Windows 10/11 vorinstalliert. Der Loader
// (third_party/webview2, OpenWebView2Loader) ist statisch eingebaut,
// es wird also keine WebView2Loader.dll gebraucht.
#include "ui_window.h"
#include <dwmapi.h>
#include <shlobj.h>
#include "WebView2.h"

namespace uiwin {
namespace {

HWND g_hwnd;
ICoreWebView2Environment* g_env;
ICoreWebView2Controller* g_ctl;
ICoreWebView2* g_wv;
std::wstring g_url;
Callbacks g_cb;
bool g_failed;

const GUID kIidEnvDone = {0x4e8a3389, 0xc9d8, 0x4bd2, {0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d}};
const GUID kIidCtlDone = {0x6c4819f3, 0xc9b7, 0x4260, {0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c}};
const COLORREF kBg = RGB(0x1c, 0x22, 0x29);

template <class I>
struct ComBase : I {
  ULONG ref = 1;
  GUID iid;
  explicit ComBase(const GUID& g) : iid(g) {}
  virtual ~ComBase() {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, iid)) { *ppv = this; AddRef(); return S_OK; }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref); }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = InterlockedDecrement(&ref);
    if (!r) delete this;
    return r;
  }
};

void releaseAll() {
  if (g_ctl) { g_ctl->Close(); g_ctl->Release(); }
  if (g_wv) g_wv->Release();
  if (g_env) g_env->Release();
  g_ctl = nullptr; g_wv = nullptr; g_env = nullptr;
}

void fail() {
  if (g_failed) return;
  g_failed = true;
  releaseAll();
  if (g_hwnd) { HWND h = g_hwnd; g_hwnd = nullptr; DestroyWindow(h); }
  if (g_cb.failed) g_cb.failed();
}

void resize() {
  if (!g_ctl || !g_hwnd) return;
  RECT r;
  GetClientRect(g_hwnd, &r);
  g_ctl->put_Bounds(r);
}

struct CtlDone : ComBase<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler> {
  CtlDone() : ComBase(kIidCtlDone) {}
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Controller* ctl) override {
    if (FAILED(hr) || !ctl) { fail(); return S_OK; }
    if (!g_hwnd) { ctl->Close(); return S_OK; }   // Fenster inzwischen zu
    ctl->AddRef();
    g_ctl = ctl;
    g_ctl->get_CoreWebView2(&g_wv);
    if (g_wv) {
      ICoreWebView2Settings* s = nullptr;
      if (SUCCEEDED(g_wv->get_Settings(&s)) && s) {
        s->put_AreDevToolsEnabled(FALSE);
        s->put_AreDefaultContextMenusEnabled(FALSE);
        s->put_IsStatusBarEnabled(FALSE);
        s->Release();
      }
      g_wv->Navigate(g_url.c_str());
    }
    resize();
    g_ctl->put_IsVisible(TRUE);
    g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    return S_OK;
  }
};

struct EnvDone : ComBase<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler> {
  EnvDone() : ComBase(kIidEnvDone) {}
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Environment* env) override {
    if (FAILED(hr) || !env) { fail(); return S_OK; }
    if (!g_hwnd) return S_OK;
    env->AddRef();
    g_env = env;
    CtlDone* h = new CtlDone();
    HRESULT r = g_env->CreateCoreWebView2Controller(g_hwnd, h);
    h->Release();
    if (FAILED(r)) fail();
    return S_OK;
  }
};

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_SIZE:
      resize();
      return 0;
    case WM_MOVE:
    case WM_MOVING:
      if (g_ctl) g_ctl->NotifyParentWindowPositionChanged();
      break;
    case WM_SETFOCUS:
      if (g_ctl) g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return 0;
    case WM_GETMINMAXINFO: {
      UINT dpi = GetDpiForWindow(h);
      auto mm = reinterpret_cast<MINMAXINFO*>(l);
      mm->ptMinTrackSize.x = MulDiv(860, dpi, 96);
      mm->ptMinTrackSize.y = MulDiv(600, dpi, 96);
      return 0;
    }
    case WM_DPICHANGED: {
      auto r = reinterpret_cast<RECT*>(l);
      SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case WM_ERASEBKGND: {
      RECT r;
      GetClientRect(h, &r);
      HBRUSH b = CreateSolidBrush(kBg);
      FillRect(reinterpret_cast<HDC>(w), &r, b);
      DeleteObject(b);
      return 1;
    }
    case WM_CLOSE: {
      WINDOWPLACEMENT wp{sizeof wp};
      GetWindowPlacement(h, &wp);
      releaseAll();
      g_hwnd = nullptr;
      DestroyWindow(h);
      if (g_cb.closed) g_cb.closed(wp.rcNormalPosition);
      return 0;
    }
  }
  return DefWindowProcW(h, m, w, l);
}

std::wstring userDataFolder() {
  PWSTR p = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) {
    dir = std::wstring(p) + L"\\PixelMon";
    CoTaskMemFree(p);
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\WebView2";
  }
  return dir;
}

}  // namespace

bool isOpen() { return g_hwnd != nullptr; }

void focus() {
  if (!g_hwnd) return;
  if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
  SetForegroundWindow(g_hwnd);
}

void close() {
  if (g_hwnd) SendMessageW(g_hwnd, WM_CLOSE, 0, 0);
}

bool open(HINSTANCE inst, const std::wstring& url, HICON bigIcon, HICON smallIcon, const RECT& rect, Callbacks cb) {
  if (g_hwnd) { focus(); return true; }
  g_url = url;
  g_cb = cb;
  g_failed = false;

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = bigIcon;
    wc.hIconSm = smallIcon;
    wc.lpszClassName = L"PixelMonWindow";
    RegisterClassExW(&wc);
    registered = true;
  }

  UINT dpi = GetDpiForSystem();
  int w = MulDiv(1120, dpi, 96), h = MulDiv(800, dpi, 96);
  int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
  if (rect.right > rect.left && rect.bottom > rect.top) {   // gespeicherte Position, falls sichtbar
    RECT r = rect;
    if (MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) {
      x = r.left; y = r.top; w = r.right - r.left; h = r.bottom - r.top;
    }
  }
  g_hwnd = CreateWindowExW(0, L"PixelMonWindow", L"PixelMon", WS_OVERLAPPEDWINDOW, x, y, w, h,
                           nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return false;

  // Dunkle Titelleiste passend zur Oberflaeche (Windows 10 20H1+ / 11)
  BOOL dark = TRUE;
  DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
  COLORREF caption = kBg, text = RGB(0xe6, 0xeb, 0xf1);
  DwmSetWindowAttribute(g_hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof caption);
  DwmSetWindowAttribute(g_hwnd, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof text);

  ShowWindow(g_hwnd, SW_SHOW);
  UpdateWindow(g_hwnd);

  SetEnvironmentVariableW(L"WEBVIEW2_DEFAULT_BACKGROUND_COLOR", L"FF1C2229");   // kein weisser Blitz
  std::wstring udf = userDataFolder();
  EnvDone* h2 = new EnvDone();
  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, udf.empty() ? nullptr : udf.c_str(), nullptr, h2);
  h2->Release();
  if (FAILED(hr)) { fail(); return false; }
  return !g_failed;
}

}  // namespace uiwin
