#include "ui/imgui/screens/lyrics/TaskbarLayout.h"

#if defined(_WIN32)
#include <UIAutomation.h>
#include <wrl/client.h>

namespace TaskbarLayout {

    namespace {
        using Microsoft::WRL::ComPtr;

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
            if (!occupied.empty()) {
                HWND tray = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr);
                RECT rect = {};
                if (tray && GetWindowRect(tray, &rect)) {
                    occupied.push_back(rect);
                }
            }
            return occupied;
        }
    }

    Placement query() {
        Placement result;
        HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (!bar || !IsWindowVisible(bar) || !GetWindowRect(bar, &result.bounds) ||
            result.bounds.right - result.bounds.left <= result.bounds.bottom - result.bounds.top) {
            return {};
        }
        result.bar = bar;
        result.dpi = GetDpiForWindow(bar);
        if (!result.dpi || FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
            return {};
        }
        auto occupied = buttons(bar);
        CoUninitialize();
        result.slot = leftSlot(result.bounds, std::move(occupied), result.dpi);
        DWORD light = 0;
        DWORD size = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        result.light = light != 0;
        return result;
    }

    bool visible(const Placement& placement) {
        RECT current = {};
        if (IsRectEmpty(&placement.slot) || !IsWindowVisible(placement.bar) ||
            !GetWindowRect(placement.bar, &current) || !EqualRect(&placement.bounds, &current)) {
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
        return GetAncestor(WindowFromPoint(edge), GA_ROOT) == placement.bar;
    }
}
#endif
