#include "ui/imgui/screens/lyrics/TaskbarLayout.h"

#if defined(_WIN32)
#include <UIAutomation.h>
#include <utility>
#include <wrl/client.h>

namespace TaskbarLayout {

    namespace {
        using Microsoft::WRL::ComPtr;

        struct ComScope {
            HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

            ~ComScope() {
                if (SUCCEEDED(result)) {
                    CoUninitialize();
                }
            }
        };

        std::vector<RECT> buttons(HWND bar) {
            ComPtr<IUIAutomation> automation;
            ComPtr<IUIAutomationElement> root;
            ComPtr<IUIAutomationCacheRequest> cache;
            ComPtr<IUIAutomationCondition> all;
            ComPtr<IUIAutomationElementArray> elements;
            if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&automation))) ||
                FAILED(automation->ElementFromHandle(bar, &root)) || !root ||
                FAILED(automation->CreateCacheRequest(&cache)) ||
                FAILED(cache->AddProperty(UIA_ControlTypePropertyId)) ||
                FAILED(cache->AddProperty(UIA_BoundingRectanglePropertyId)) ||
                FAILED(automation->CreateTrueCondition(&all)) ||
                FAILED(root->FindAllBuildCache(TreeScope_Descendants, all.Get(), cache.Get(), &elements)) ||
                !elements) {
                return {};
            }

            std::vector<RECT> occupied;
            int count = 0;
            elements->get_Length(&count);
            for (int i = 0; i < count; ++i) {
                ComPtr<IUIAutomationElement> item;
                CONTROLTYPEID type = 0;
                RECT rect = {};
                if (FAILED(elements->GetElement(i, &item)) || !item || FAILED(item->get_CachedControlType(&type)) ||
                    type == UIA_PaneControlTypeId || type == UIA_ToolBarControlTypeId ||
                    type == UIA_ListControlTypeId || type == UIA_GroupControlTypeId ||
                    FAILED(item->get_CachedBoundingRectangle(&rect)) || IsRectEmpty(&rect)) {
                    continue;
                }
                occupied.push_back(rect);
            }
            return occupied;
        }

        bool iconsOnLeft(HWND bar) {
            DWORD align = 0;
            DWORD size = sizeof(align);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                             L"TaskbarAl", RRF_RT_REG_DWORD, nullptr, &align, &size) == ERROR_SUCCESS) {
                return align == 0;
            }
            // The classic taskbar has a separate Start window and no alignment setting.
            return FindWindowExW(bar, nullptr, L"Start", nullptr) != nullptr;
        }
    }

    bool lightTheme() {
        DWORD light = 0;
        DWORD size = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        return light != 0;
    }

    Placement query(TaskbarLyrics::Position position, int maxWidth) {
        Placement result;
        HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (!bar || !IsWindowVisible(bar) || !GetWindowRect(bar, &result.bounds) ||
            result.bounds.right - result.bounds.left <= result.bounds.bottom - result.bounds.top) {
            return {};
        }
        result.bar = bar;
        result.dpi = GetDpiForWindow(bar);
        ComScope com;
        if (!result.dpi || (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE)) {
            return {};
        }
        auto occupied = buttons(bar);
        if (occupied.empty()) {
            return {};
        }
        const bool left = iconsOnLeft(bar);
        result.alignRight = position == TaskbarLyrics::Position::Auto ? left : position == TaskbarLyrics::Position::Right;
        HWND tray = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr);
        RECT rect = {};
        if (tray && GetWindowRect(tray, &rect)) {
            occupied.push_back(rect);
            if (result.alignRight) {
                result.tray = tray;
                result.trayBounds = rect;
            }
        }
        result.slot = findSlot(result.bounds, std::move(occupied), result.dpi, left, result.alignRight, maxWidth);
        result.light = lightTheme();
        return result;
    }

    bool current(const Placement& placement) {
        RECT bounds = {};
        if (!IsWindowVisible(placement.bar) || !GetWindowRect(placement.bar, &bounds) ||
            !EqualRect(&placement.bounds, &bounds)) {
            return false;
        }
        return !placement.tray ||
                (GetWindowRect(placement.tray, &bounds) && EqualRect(&placement.trayBounds, &bounds));
    }

    bool contains(HWND bar, POINT point, HWND overlay) {
        HWND root = GetAncestor(WindowFromPoint(point), GA_ROOT);
        return root && (root == bar || root == overlay);
    }

    bool visible(const Placement& placement) {
        if (IsRectEmpty(&placement.slot)) {
            return false;
        }
        const RECT& slot = placement.slot;
        POINT edge = {slot.right - 1, (slot.top + slot.bottom) / 2};
        MONITORINFO info = {sizeof(info)};
        auto monitor = MonitorFromWindow(placement.bar, MONITOR_DEFAULTTONULL);
        RECT visible = {};
        if (!monitor || !GetMonitorInfoW(monitor, &info) || !IntersectRect(&visible, &slot, &info.rcMonitor) ||
            !EqualRect(&visible, &slot)) {
            return false;
        }
        // The last pixel stays transparent even when the playback controls are interactive.
        return contains(placement.bar, edge);
    }
}
#endif
