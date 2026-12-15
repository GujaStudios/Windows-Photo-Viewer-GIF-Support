#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <deque>
#include <mutex>
#include <algorithm>
#include <memory>
#include "MinHook.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")

#define WM_APP_ACTIVATE (WM_APP + 1)
#define WM_APP_CHECK_TITLE (WM_APP + 2)

using Microsoft::WRL::ComPtr;

HINSTANCE g_hInstance = NULL;
HWND g_hwndMain = NULL;
HWND g_hwndOverlay = NULL;
HHOOK g_hCallWndHook = NULL;
ULONG_PTR g_GdiplusToken;

std::deque<std::wstring> g_RecentGifs;
std::mutex g_GifMutex;

class GifPlayer {
private:
    std::vector<BYTE> m_buffer; 
    ComPtr<IStream> m_stream;
    std::unique_ptr<Gdiplus::Image> m_image;
    UINT m_frameCount = 0;
    UINT m_currentFrame = 0;
    std::vector<UINT> m_frameDelays;
    UINT m_loopCount = 0; 
    UINT m_loopsDone = 0;

public:
    bool Load(const std::wstring& path) {
        m_image.reset();
        m_stream.Reset();
        m_frameCount = 0;
        m_currentFrame = 0;
        m_loopsDone = 0;
        m_frameDelays.clear();

        // Added FILE_SHARE_DELETE for broader compatibility if WPV is holding locks
        HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) return false;
        
        DWORD size = GetFileSize(hFile, NULL);
        if (size == INVALID_FILE_SIZE || size == 0) { CloseHandle(hFile); return false; }
        
        m_buffer.resize(size);
        DWORD bytesRead = 0;
        if (!ReadFile(hFile, m_buffer.data(), size, &bytesRead, NULL) || bytesRead != size) {
            CloseHandle(hFile);
            return false;
        }
        CloseHandle(hFile);

        m_stream.Attach(SHCreateMemStream(m_buffer.data(), size));
        if (!m_stream) return false;

        m_image = std::make_unique<Gdiplus::Image>(m_stream.Get());
        if (m_image->GetLastStatus() != Gdiplus::Ok) return false;

        GUID guid = Gdiplus::FrameDimensionTime;
        m_frameCount = m_image->GetFrameCount(&guid);
        if (m_frameCount <= 1) return false; 

        UINT propSize = m_image->GetPropertyItemSize(PropertyTagFrameDelay);
        if (propSize > 0) {
            std::vector<BYTE> propBuf(propSize);
            Gdiplus::PropertyItem* propItem = (Gdiplus::PropertyItem*)propBuf.data();
            if (m_image->GetPropertyItem(PropertyTagFrameDelay, propSize, propItem) == Gdiplus::Ok && propItem->type == PropertyTagTypeLong) {
                for (UINT i = 0; i < m_frameCount && i < (propItem->length / 4); ++i) {
                    UINT ms = ((long*)propItem->value)[i] * 10;
                    if (ms <= 10) ms = 100; 
                    m_frameDelays.push_back(ms);
                }
            }
        }
        if (m_frameDelays.empty()) m_frameDelays.resize(m_frameCount, 100);

        UINT loopPropSize = m_image->GetPropertyItemSize(PropertyTagLoopCount);
        if (loopPropSize > 0) {
            std::vector<BYTE> propBuf(loopPropSize);
            Gdiplus::PropertyItem* propItem = (Gdiplus::PropertyItem*)propBuf.data();
            if (m_image->GetPropertyItem(PropertyTagLoopCount, loopPropSize, propItem) == Gdiplus::Ok && propItem->type == PropertyTagTypeShort) {
                m_loopCount = *((short*)propItem->value);
            }
        }
        return true;
    }

    void Draw(HDC hdc, RECT rc) {
        if (!m_image || m_frameCount == 0) return;
        Gdiplus::Graphics graphics(hdc);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeBilinear);
        Gdiplus::SolidBrush bgBrush(Gdiplus::Color(255, 238, 243, 250));
        graphics.FillRectangle(&bgBrush, (INT)rc.left, (INT)rc.top, (INT)(rc.right - rc.left), (INT)(rc.bottom - rc.top));

        GUID guid = Gdiplus::FrameDimensionTime;
        m_image->SelectActiveFrame(&guid, m_currentFrame);

        UINT w = m_image->GetWidth();
        UINT h = m_image->GetHeight();
        if (w == 0 || h == 0) return;

        float scale = min((float)(rc.right - rc.left) / w, (float)(rc.bottom - rc.top) / h);
        UINT nw = (UINT)(w * scale);
        UINT nh = (UINT)(h * scale);
        UINT nx = rc.left + (rc.right - rc.left - nw) / 2;
        UINT ny = rc.top + (rc.bottom - rc.top - nh) / 2;

        graphics.DrawImage(m_image.get(), (INT)nx, (INT)ny, (INT)nw, (INT)nh);
    }

    void Advance() {
        m_currentFrame++;
        if (m_currentFrame >= m_frameCount) {
            m_currentFrame = 0;
            if (m_loopCount > 0) m_loopsDone++;
        }
    }
    
    UINT GetNextDelay() { return m_frameDelays.empty() ? 100 : m_frameDelays[m_currentFrame]; }
    bool ShouldPlay() { return (m_loopCount == 0 || m_loopsDone < m_loopCount); }
};

GifPlayer g_GifPlayer;

typedef HANDLE(WINAPI* PFN_CREATEFILEW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
PFN_CREATEFILEW pOriginalCreateFileW = nullptr;

HANDLE WINAPI Hooked_CreateFileW(LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode, LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplateFile) {
    if (lpFileName) {
        std::wstring path(lpFileName);
        
        // Resolve 8.3 short paths if Windows passes them, ensuring substrings match
        WCHAR longPath[MAX_PATH];
        if (GetLongPathNameW(lpFileName, longPath, MAX_PATH)) {
            path = longPath;
        }

        if (path.length() >= 4) {
            std::wstring ext = path.substr(path.length() - 4);
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            
            if (ext == L".gif") {
                {
                    std::lock_guard<std::mutex> lock(g_GifMutex);
                    if (g_RecentGifs.empty() || g_RecentGifs.front() != path) {
                        g_RecentGifs.push_front(path);
                        if (g_RecentGifs.size() > 20) g_RecentGifs.pop_back();
                    }
                }
                // Notify the main thread to immediately check if the title just changed
                if (g_hwndMain) {
                    PostMessageW(g_hwndMain, WM_APP_CHECK_TITLE, 0, 0);
                }
            }
        }
    }
    return pOriginalCreateFileW(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
}

struct EnumData { HWND hBest; int maxArea; };
BOOL CALLBACK EnumChildProc(HWND hwnd, LPARAM lParam) {
    // CRITICAL: Prevent the overlay itself from being selected as the "Canvas"!
    if (hwnd == g_hwndOverlay) return TRUE; 

    EnumData* data = (EnumData*)lParam;
    RECT rc; GetClientRect(hwnd, &rc);
    int area = (rc.right - rc.left) * (rc.bottom - rc.top);
    if (area > data->maxArea) { data->maxArea = area; data->hBest = hwnd; }
    return TRUE;
}

HWND FindCanvasChild(HWND parent) {
    EnumData data = { NULL, 0 };
    EnumChildWindows(parent, EnumChildProc, (LPARAM)&data);
    return data.hBest;
}

void CheckWindowTitle(LPCWSTR title) {
    if (!title) return;
    std::wstring t(title);
    // The viewer name is localized and the file name can contain " - " too.
    const auto separator = t.rfind(L" - ");
    
    static std::wstring currentlyPlayingPath = L""; 
    
    if (separator != std::wstring::npos && separator > 0) {
        std::wstring windowName = t.substr(0, separator);
        
        // Make the window name lower-case for a safe, case-insensitive search
        std::wstring windowNameLower = windowName;
        std::transform(windowNameLower.begin(), windowNameLower.end(), windowNameLower.begin(), ::towlower);
        
        std::wstring fullPath;
        {
            std::lock_guard<std::mutex> lock(g_GifMutex);
            for (const auto& p : g_RecentGifs) {
                std::wstring pLower = p;
                std::transform(pLower.begin(), pLower.end(), pLower.begin(), ::towlower);
                if (pLower.find(windowNameLower) != std::wstring::npos) { 
                    fullPath = p; 
                    break;
                }
            }
        }
        
        if (!fullPath.empty()) {
            if (currentlyPlayingPath != fullPath) {
                // New GIF detected
                if (g_GifPlayer.Load(fullPath)) {
                    currentlyPlayingPath = fullPath;
                    HWND hCanvas = FindCanvasChild(g_hwndMain);
                    if (hCanvas) {
                        RECT rc; GetWindowRect(hCanvas, &rc);
                        MapWindowPoints(HWND_DESKTOP, g_hwndMain, (LPPOINT)&rc, 2);
                        SetWindowPos(g_hwndOverlay, HWND_TOP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_NOACTIVATE);
                    }
                    ShowWindow(g_hwndOverlay, SW_SHOW);
                    SetTimer(g_hwndOverlay, 1, g_GifPlayer.GetNextDelay(), NULL);
                    return;
                }
            } else {
                // GIF already playing. Force it into correct layout in case canvas changed
                HWND hCanvas = FindCanvasChild(g_hwndMain);
                if (hCanvas) {
                    RECT rc; GetWindowRect(hCanvas, &rc);
                    MapWindowPoints(HWND_DESKTOP, g_hwndMain, (LPPOINT)&rc, 2);
                    SetWindowPos(g_hwndOverlay, HWND_TOP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_NOACTIVATE);
                }
                ShowWindow(g_hwndOverlay, SW_SHOW);
                return;
            }
        }
    }
    
    // Not a valid GIF, revert to WPV native rendering
    currentlyPlayingPath = L""; 
    KillTimer(g_hwndOverlay, 1);
    ShowWindow(g_hwndOverlay, SW_HIDE);
}

LRESULT CALLBACK MainWndSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    switch (uMsg) {
        case WM_APP_CHECK_TITLE: {
            WCHAR title[1024];
            if (GetWindowTextW(hWnd, title, 1024)) {
                CheckWindowTitle(title);
            }
            return 0;
        }
        case WM_SIZE: {
            LRESULT res = DefSubclassProc(hWnd, uMsg, wParam, lParam);
            if (g_hwndOverlay) {
                HWND hCanvas = FindCanvasChild(hWnd);
                if (hCanvas) {
                    RECT rc; GetWindowRect(hCanvas, &rc);
                    MapWindowPoints(HWND_DESKTOP, hWnd, (LPPOINT)&rc, 2);
                    SetWindowPos(g_hwndOverlay, HWND_TOP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_NOACTIVATE);
                }
            }
            return res;
        }
        case WM_SETTEXT: {
            LRESULT res = DefSubclassProc(hWnd, uMsg, wParam, lParam);
            CheckWindowTitle((LPCWSTR)lParam);
            return res;
        }
        case WM_ACTIVATE:
            if (g_hwndOverlay) SendMessage(g_hwndOverlay, WM_APP_ACTIVATE, wParam, lParam);
            break;
        case WM_DESTROY:
            RemoveWindowSubclass(hWnd, MainWndSubclassProc, 1);
            break;
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

LRESULT CALLBACK OverlayWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC hdc = BeginPaint(hWnd, &ps);
            RECT rc; GetClientRect(hWnd, &rc);
            HDC memDC = CreateCompatibleDC(hdc);
            HBITMAP memBitmap = CreateCompatibleBitmap(hdc, rc.right - rc.left, rc.bottom - rc.top);
            HBITMAP oldBitmap = (HBITMAP)SelectObject(memDC, memBitmap);
            
            g_GifPlayer.Draw(memDC, rc);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);
            
            SelectObject(memDC, oldBitmap);
            DeleteObject(memBitmap); DeleteDC(memDC);
            EndPaint(hWnd, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wParam == 1) {
                // Ensure our window wasn't buried behind a newly created native canvas window
                SetWindowPos(hWnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                
                g_GifPlayer.Advance();
                InvalidateRect(hWnd, NULL, FALSE);
                if (g_GifPlayer.ShouldPlay()) SetTimer(hWnd, 1, g_GifPlayer.GetNextDelay(), NULL);
                else KillTimer(hWnd, 1);
            }
            return 0;
        case WM_APP_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) KillTimer(hWnd, 1);
            else if (g_GifPlayer.ShouldPlay()) SetTimer(hWnd, 1, g_GifPlayer.GetNextDelay(), NULL);
            return 0;
        case WM_ERASEBKGND:
            return 1; 
    }
    return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

void InitializeOverlay(HWND hwndParent) {
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = g_hInstance;
    wc.lpszClassName = L"WpvGifOverlayClass";
    RegisterClassExW(&wc);
    
    g_hwndOverlay = CreateWindowExW(0, L"WpvGifOverlayClass", NULL, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, hwndParent, NULL, g_hInstance, NULL);
    SetWindowSubclass(hwndParent, MainWndSubclassProc, 1, 0);
    
    WCHAR title[1024];
    if (GetWindowTextW(hwndParent, title, 1024)) CheckWindowTitle(title);
}

LRESULT CALLBACK CallWndProcHook(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode >= 0) {
        CWPSTRUCT* cwp = (CWPSTRUCT*)lParam;
        if (cwp->message == WM_CREATE && !g_hwndMain) {
            WCHAR className[256];
            if (GetClassNameW(cwp->hwnd, className, 256) && wcscmp(className, L"Photo_Lightweight_Viewer") == 0) {
                g_hwndMain = cwp->hwnd;
                InitializeOverlay(cwp->hwnd);
            }
        }
    }
    return CallNextHookEx(g_hCallWndHook, nCode, wParam, lParam);
}

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow) {
    g_hInstance = hInstance;
    
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    Gdiplus::GdiplusStartup(&g_GdiplusToken, &gdiplusStartupInput, NULL);
    
    int argc;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring targetFile = L"";
    
    if (argv && argc > 1) {
        targetFile = argv[1];
        if (_wcsicmp(PathFindExtensionW(targetFile.c_str()), L".gif") == 0) {
            std::lock_guard<std::mutex> lock(g_GifMutex);
            g_RecentGifs.push_front(targetFile);
        }
    }
    if (argv) LocalFree(argv);

    if (targetFile.empty()) return 0; 

    if (MH_Initialize() == MH_OK) {
        MH_CreateHook(&CreateFileW, &Hooked_CreateFileW, reinterpret_cast<LPVOID*>(&pOriginalCreateFileW));
        MH_EnableHook(&CreateFileW);
    }

    HMODULE hWpv = LoadLibraryW(L"C:\\Program Files\\Windows Photo Viewer\\PhotoViewer.dll");
    if (!hWpv) return 1;

    typedef void (WINAPI *PIMAGEVIEW_FULLSCREENW)(HWND, HINSTANCE, LPCWSTR, int);
    PIMAGEVIEW_FULLSCREENW pImageView = (PIMAGEVIEW_FULLSCREENW)GetProcAddress(hWpv, "ImageView_FullscreenW");
    
    if (pImageView) {
        g_hCallWndHook = SetWindowsHookExW(WH_CALLWNDPROC, CallWndProcHook, NULL, GetCurrentThreadId());
        
        pImageView(NULL, hInstance, targetFile.c_str(), nCmdShow);
        
        if (g_hCallWndHook) UnhookWindowsHookEx(g_hCallWndHook);
    }

    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
    Gdiplus::GdiplusShutdown(g_GdiplusToken);
    return 0;
}
