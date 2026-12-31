#include "web.hpp"
#include "guest.hpp"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace {
std::string address, folder; double zoom = 1; int box[4];
void tell(const char *format, const std::string &a = "", const std::string &b = "") {      // one line, whatever the site wrote in it
    static std::mutex lock;
    std::string l = std::string(format) + (a.empty() ? "" : " " + a) + (b.empty() ? "" : " " + b);
    for (char &c : l) if (c == '\n' || c == '\r') c = ' ';
    std::lock_guard<std::mutex> g(lock);
    printf("%s\n", l.c_str()); fflush(stdout);
}
std::string file_name(const std::string &suggested) {
    std::string n = suggested.substr(suggested.find_last_of("/\\") + 1), out;
    for (char c : n) out += u8(c) < 32 || u8(c) > 126 || std::strchr("<>:\"|?*", c) ? '_' : c;
    if (out.empty() || out[0] == '.') out = "mod" + out;
    return out.size() > 150 ? out.substr(out.size() - 150) : out;
}
bool read_line(std::string &l) {
    l.clear();
    for (int c; (c = getchar()) != EOF;) if (c == '\n') return true; else if (c != '\r') l += char(c);
    return false;
}
}

#ifndef _WIN32
#include <dlfcn.h>
// WebKitGTK of the system, looked for only now, inside the X11 window of the launcher
namespace {
void *library;
template <class R = void, class... A> R f(const char *name, A... a) {
    void *p = dlsym(library, name);
    if (!p) { tell("none"); std::_Exit(3); }
    return reinterpret_cast<R (*)(A...)>(p)(a...);
}
struct Problem { u32 domain; int code; char *message; };
void *view, *plug, *download; bool inside, hidden, cancelled; u32 told;

void connect(void *object, const char *signal, void *function) { f<unsigned long>("g_signal_connect_data", object, signal, function, (void *)nullptr, (void *)nullptr, 0); }
void place() {
    if (!inside) return;
    void *w = f<void *>("gtk_widget_get_window", plug);
    if (hidden) f<>("gdk_window_hide", w); else { f<>("gdk_window_move_resize", w, box[0], box[1], box[2], box[3]); f<>("gtk_window_resize", plug, box[2], box[3]); f<>("gdk_window_show", w); }
}
int policy(void *, void *decision, int type, void *) {
    if (type == 1) {            // a link for another window
        void *action = f<void *>("webkit_navigation_policy_decision_get_navigation_action", decision);
        const char *to = f<const char *>("webkit_uri_request_get_uri", f<void *>("webkit_navigation_action_get_request", action));
        if (to && f<int>("webkit_navigation_action_is_user_gesture", action)) tell("open", to);
        f<>("webkit_policy_decision_ignore", decision);
        return 1;
    }
    if (type == 2 && !f<int>("webkit_response_policy_decision_is_mime_type_supported", decision)) { f<>("webkit_policy_decision_download", decision); return 1; }
    return 0;
}
void loaded(void *, int event, void *) { if (event == 3) tell("loaded"); }
int load_failed(void *, int, const char *, Problem *p, void *) {
    if (p->code == 102 || p->code == 302 || p->code == 204) return 0;     // it became a download, or another page took its place
    tell("broken", p->message);
    return 0;
}
void died(void *, int, void *) { tell("broken", "WebKit"); }
int destination(void *d, const char *suggested, void *) {
    const std::string name = file_name(suggested ? suggested : ""), path = folder + "/" + name + ".part";
    remove(path.c_str());
    if (f<unsigned>("webkit_get_major_version") > 2 || f<unsigned>("webkit_get_minor_version") >= 40) f<>("webkit_download_set_destination", d, path.c_str());
    else { char *uri = f<char *>("g_filename_to_uri", path.c_str(), (const char *)nullptr, (void *)nullptr); f<>("webkit_download_set_destination", d, (const char *)uri); }
    void *r = f<void *>("webkit_download_get_response", d);
    tell("start", std::to_string(r ? f<u64>("webkit_uri_response_get_content_length", r) : 0), name);
    return 1;
}
void received(void *d, u64, void *) {
    const u32 now = u32(f<int64_t>("g_get_monotonic_time") / 1000);
    if (d != download || now - told < 150) return;
    told = now; tell("got", std::to_string(f<u64>("webkit_download_get_received_data_length", d)));
}
void failed(void *d, Problem *p, void *) { if (d == download) { download = nullptr; if (!cancelled) tell("failed", p->message); } }
void finished(void *d, void *) { if (d == download) { tell("got", std::to_string(f<u64>("webkit_download_get_received_data_length", d))); download = nullptr; tell("done"); } }     // comes after `failed` too
void started(void *, void *d, void *) {
    if (download) { f<>("webkit_download_cancel", d); return; }      // one at a time
    download = f<void *>("g_object_ref", d); cancelled = false; told = 0;
    connect(d, "decide-destination", (void *)&destination); connect(d, "received-data", (void *)&received); connect(d, "failed", (void *)&failed); connect(d, "finished", (void *)&finished);
}
int pressed(void *, void *, void *) {           // the keyboard goes to the page too, as for the search in it or a question of the site
    if (inside) {
        void *w = f<void *>("gtk_widget_get_window", plug), *display = f<void *>("gdk_x11_get_default_xdisplay");
        f<int>("XSetInputFocus", display, f<unsigned long>("gdk_x11_window_get_xid", w), 2, 0ul);
    }
    return 0;
}
int closed(void *, void *, void *) { std::_Exit(0); }
int order(void *line) {
    const std::unique_ptr<std::string> l(static_cast<std::string *>(line));
    if (std::sscanf(l->c_str(), "place %d %d %d %d", &box[0], &box[1], &box[2], &box[3]) == 4) place();
    else if (*l == "hide" || *l == "show") { hidden = *l == "hide"; place(); }
    else if (*l == "back") f<>("webkit_web_view_go_back", view);
    else if (*l == "cancel" && download) { cancelled = true; f<>("webkit_download_cancel", download); }
    return 0;
}
}
int web_page(int count, char **words) {
    if (count < 8) return 2;
    const unsigned long parent = std::strtoul(words[0], nullptr, 10);
    address = words[1]; folder = words[2]; zoom = std::atof(words[3]);
    for (int i = 0; i < 4; i++) box[i] = std::atoi(words[4 + i]);
    inside = parent != 0;
    for (const char *n : {"libwebkit2gtk-4.1.so.0", "libwebkit2gtk-4.0.so.37"}) if (!library) library = dlopen(n, RTLD_NOW | RTLD_GLOBAL);
    // The launcher has already measured the screen; and the picture made by the graphics card stays white on some of them
    setenv("GDK_SCALE", "1", 1); setenv("GDK_DPI_SCALE", "1", 1); setenv("WEBKIT_DISABLE_COMPOSITING_MODE", "1", 0); setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", 0);
    if (!library) { tell("none"); return 3; }
    if (inside) f<>("gdk_set_allowed_backends", "x11");
    if (!f<int>("gtk_init_check", (void *)nullptr, (void *)nullptr)) { tell("none"); return 3; }
    void *context = f<void *>("webkit_web_context_new_ephemeral");        // nothing stays on the disk
    connect(context, "download-started", (void *)&started);
    view = f<void *>("webkit_web_view_new_with_context", context);
    connect(view, "decide-policy", (void *)&policy); connect(view, "load-changed", (void *)&loaded); connect(view, "load-failed", (void *)&load_failed);
    connect(view, "web-process-terminated", (void *)&died); connect(view, "button-press-event", (void *)&pressed);
    f<>("webkit_web_view_set_zoom_level", view, zoom);
    plug = inside ? f<void *>("gtk_plug_new", parent) : f<void *>("gtk_window_new", 0);
    if (!inside) { f<>("gtk_window_set_title", plug, "KOTOR Reforged"); f<>("gtk_window_set_default_size", plug, box[2], box[3]); connect(plug, "delete-event", (void *)&closed); }
    f<>("gtk_container_add", plug, view);
    if (inside) { f<>("gtk_widget_realize", plug); place(); }
    f<>("gtk_widget_show_all", plug);
    place();
    f<>("webkit_web_view_load_uri", view, address.c_str());
    std::thread([] { std::string l; while (read_line(l)) f<unsigned>("g_idle_add", (void *)&order, (void *)new std::string(l)); std::_Exit(0); }).detach();     // no launcher any more
    f<>("gtk_main");
    return 0;
}
#elif defined(KOTOR_NO_WEB)
int web_page(int, char **) { tell("none"); return 3; }
#else
#include <windows.h>
#include <WebView2.h>
// Edge WebView2, which is a part of Windows 11 and of most Windows 10
namespace {
std::wstring wide(const std::string &s, UINT page = CP_ACP) { std::wstring w(s.size() + 1, 0); w.resize(size_t(std::max(MultiByteToWideChar(page, 0, s.c_str(), int(s.size()), w.data(), int(w.size())), 0))); return w; }
std::string narrow(const wchar_t *w) { char t[4096] = {}; if (w) WideCharToMultiByte(CP_UTF8, 0, w, -1, t, sizeof t - 1, nullptr, nullptr); return t; }
// What WebView2 calls back: an object with one method
template <class I, class... A> struct Call : I {
    std::function<void(A...)> f; ULONG count = 0;
    explicit Call(std::function<void(A...)> g) : f(std::move(g)) {}
    virtual ~Call() = default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **p) override { *p = this; AddRef(); return S_OK; }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++count; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG n = --count; if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE Invoke(A... a) override { f(a...); return S_OK; }
};
constexpr GUID VIEW_4 = {0x20d02d59, 0x6df2, 0x42dc, {0xbd, 0x06, 0xf9, 0x8a, 0x69, 0x4b, 0x13, 0x02}};
HWND window; ICoreWebView2Controller *controller; ICoreWebView2 *view; ICoreWebView2DownloadOperation *download; bool cancelled; DWORD told;

void place() { SetWindowPos(window, HWND_TOP, box[0], box[1], box[2], box[3], SWP_NOACTIVATE); if (controller) controller->put_Bounds({0, 0, box[2], box[3]}); }
void bytes() { INT64 n = 0; if (download) { download->get_BytesReceived(&n); tell("got", std::to_string(n)); } }
void started(ICoreWebView2DownloadStartingEventArgs *a) {
    a->put_Handled(TRUE);           // without the window of Edge for downloads
    if (download) { a->put_Cancel(TRUE); return; }
    wchar_t *path = nullptr; INT64 size = 0;
    a->get_ResultFilePath(&path);
    const std::string name = file_name(narrow(path));
    CoTaskMemFree(path);
    const std::string to = folder + "\\" + name + ".part";
    DeleteFileA(to.c_str());
    a->put_ResultFilePath(wide(to).c_str());
    a->get_DownloadOperation(&download);
    download->get_TotalBytesToReceive(&size);
    cancelled = false; told = 0;
    tell("start", std::to_string(std::max<INT64>(size, 0)), name);
    EventRegistrationToken t;
    download->add_BytesReceivedChanged(new Call<ICoreWebView2BytesReceivedChangedEventHandler, ICoreWebView2DownloadOperation *, IUnknown *>([](auto *, auto *) { if (GetTickCount() - told >= 150) { told = GetTickCount(); bytes(); } }), &t);
    download->add_StateChanged(new Call<ICoreWebView2StateChangedEventHandler, ICoreWebView2DownloadOperation *, IUnknown *>([](ICoreWebView2DownloadOperation *d, auto *) {
        COREWEBVIEW2_DOWNLOAD_STATE s;
        if (d != download || FAILED(d->get_State(&s)) || s == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) return;
        COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON why{};
        d->get_InterruptReason(&why);
        bytes();
        download = nullptr;
        if (s == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) tell("done"); else if (!cancelled) tell("failed", "Edge " + std::to_string(int(why)));
    }), &t);
}
void ready() {
    EventRegistrationToken t;
    view->add_NavigationCompleted(new Call<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2 *, ICoreWebView2NavigationCompletedEventArgs *>([](auto *, ICoreWebView2NavigationCompletedEventArgs *a) {
        BOOL good = FALSE; COREWEBVIEW2_WEB_ERROR_STATUS why{};
        a->get_IsSuccess(&good); a->get_WebErrorStatus(&why);
        if (good) tell("loaded"); else if (why != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED && why != COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED && !download) tell("broken", "Edge " + std::to_string(int(why)));
    }), &t);
    view->add_NewWindowRequested(new Call<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *>([](auto *, ICoreWebView2NewWindowRequestedEventArgs *a) {
        BOOL by_hand = FALSE; wchar_t *to = nullptr;
        a->put_Handled(TRUE); a->get_IsUserInitiated(&by_hand); a->get_Uri(&to);
        if (by_hand) tell("open", narrow(to));
        CoTaskMemFree(to);
    }), &t);
    ICoreWebView2_4 *fourth = nullptr;
    if (FAILED(view->QueryInterface(VIEW_4, reinterpret_cast<void **>(&fourth)))) { tell("none"); std::_Exit(3); }
    fourth->add_DownloadStarting(new Call<ICoreWebView2DownloadStartingEventHandler, ICoreWebView2 *, ICoreWebView2DownloadStartingEventArgs *>([](auto *, ICoreWebView2DownloadStartingEventArgs *a) { started(a); }), &t);
    place();
    controller->put_IsVisible(TRUE);
    // Edge already counts the size of the letters of Windows
    using Dpi = UINT(WINAPI *)(HWND);
    const auto dpi = reinterpret_cast<Dpi>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleA("user32"), "GetDpiForWindow")));
    const UINT letters = dpi ? dpi(window) : 96;
    controller->put_ZoomFactor(zoom * 96 / (letters ? letters : 96));
    view->Navigate(wide(address).c_str());
}
LRESULT CALLBACK messages(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m != WM_APP) return DefWindowProcA(w, m, a, b);
    const std::unique_ptr<std::string> l(reinterpret_cast<std::string *>(b));
    if (std::sscanf(l->c_str(), "place %d %d %d %d", &box[0], &box[1], &box[2], &box[3]) == 4) place();
    else if (*l == "hide" || *l == "show") ShowWindow(w, *l == "hide" ? SW_HIDE : SW_SHOWNA);
    else if (*l == "back" && view) view->GoBack();
    else if (*l == "cancel" && download) { cancelled = true; download->Cancel(); }
    return 0;
}
}
int web_page(int count, char **words) {
    if (count < 8) return 2;
    const HWND parent = reinterpret_cast<HWND>(uintptr_t(std::strtoull(words[0], nullptr, 10)));
    address = words[1]; folder = words[2]; zoom = std::atof(words[3]);
    for (int i = 0; i < 4; i++) box[i] = std::atoi(words[4 + i]);
    if (const auto aware = reinterpret_cast<BOOL(WINAPI *)(HANDLE)>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleA("user32"), "SetProcessDpiAwarenessContext")))) aware(HANDLE(-4));      // as the launcher
    using Create = HRESULT(STDAPICALLTYPE *)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions *, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *);
    const HMODULE loader = LoadLibraryA("WebView2Loader.dll");
    const auto create = loader ? reinterpret_cast<Create>(reinterpret_cast<void *>(GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions"))) : nullptr;
    if (!create) { tell("none"); return 3; }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSA c{};
    c.lpfnWndProc = messages; c.hInstance = GetModuleHandleA(nullptr); c.lpszClassName = "kotor-reforged-web"; c.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH));
    RegisterClassA(&c);
    window = CreateWindowExA(0, c.lpszClassName, "", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, box[0], box[1], box[2], box[3], parent, nullptr, c.hInstance, nullptr);
    char place_of[MAX_PATH] = {};
    GetTempPathA(sizeof place_of - 32, place_of);
    std::strcat(place_of, "kotor-reforged-web");
    const auto no = [] { tell("none"); std::_Exit(3); };
    if (!window || FAILED(create(nullptr, wide(place_of).c_str(), nullptr, new Call<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment *>([no](HRESULT r, ICoreWebView2Environment *e) {
        if (FAILED(r) || !e || FAILED(e->CreateCoreWebView2Controller(window, new Call<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller *>([no](HRESULT s, ICoreWebView2Controller *made) {
            if (FAILED(s) || !made) no();
            controller = made; made->AddRef(); made->get_CoreWebView2(&view);
            ready();
        })))) no();
    })))) no();
    std::thread([] { std::string l; while (read_line(l)) PostMessageA(window, WM_APP, 0, reinterpret_cast<LPARAM>(new std::string(l))); std::_Exit(0); }).detach();        // no launcher any more
    MSG m;
    while (GetMessageA(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageA(&m); }
    return 0;
}
#endif
