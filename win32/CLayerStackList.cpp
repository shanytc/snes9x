// Drag-and-drop priority list for the SNES and GB tilemap viewers' Layer stack.

#include "CLayerStackList.h"

#include <commctrl.h>
#include <tchar.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>

#include "wsnes9x.h"
#include "wlocale.h"
#include "../snes9x.h"

void LayerStackList::Attach(HWND hList, layerstack::Order *o) {
    list = hList;
    order = o;
    ListView_SetExtendedListViewStyle(list,
        LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    RECT rc;
    GetClientRect(list, &rc);
    LVCOLUMN col = {};
    col.mask = LVCF_WIDTH;
    col.cx = rc.right - rc.left - GetSystemMetrics(SM_CXVSCROLL);
    ListView_InsertColumn(list, 0, &col);
    SetWindowSubclass(list, Proc, 1, (DWORD_PTR)this);
}

void LayerStackList::Detach() {
    if (list) RemoveWindowSubclass(list, Proc, 1);
    list = NULL;
}

void LayerStackList::Sync(const std::vector<int> &hw, NameFn fn, int m) {
    hardware = hw;
    std::vector<int> rows = layerstack::rows(*order, hardware);
    if (rows == listed && fn == name && m == mode && order->hidden == listedHidden) return;
    name = fn;
    mode = m;
    std::vector<int> keep = SelectedIds();
    listed = rows;
    Rebuild(keep);
}

void LayerStackList::Rebuild(const std::vector<int> &selectIds) {
    bool focused = false;
    rebuilding = true;
    SendMessage(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    for (size_t i = 0; i < listed.size(); ++i) {
        const char *s = name ? name(listed[i], mode) : "";
        std::basic_string<TCHAR> text(s, s + strlen(s));
        LVITEM lv = {};
        lv.mask = LVIF_TEXT | LVIF_PARAM;
        lv.iItem = (int)i;
        lv.pszText = (LPTSTR)_L(text.c_str());
        lv.lParam = listed[i];
        ListView_InsertItem(list, &lv);
        ListView_SetCheckState(list, (int)i, layerstack::row_visible(*order, listed[i]));
        if (std::find(selectIds.begin(), selectIds.end(), listed[i]) != selectIds.end()) {
            // The focus goes to the first of them only.
            UINT state = LVIS_SELECTED | (focused ? 0 : LVIS_FOCUSED);
            ListView_SetItemState(list, (int)i, state, LVIS_SELECTED | LVIS_FOCUSED);
            focused = true;
        }
    }
    listedHidden = order->hidden;
    SendMessage(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, NULL, TRUE);
    rebuilding = false;
}

// The selected rows, top to bottom.
layerstack::Order LayerStackList::HighlightedOrder() const {
    if (!order) return layerstack::Order(0);
    layerstack::Order o = *order;
    std::vector<int> ids = SelectedIds();
    if (ids.empty()) return o;
    for (int id = 0; id < o.count; ++id)
        if (std::find(ids.begin(), ids.end(), id) == ids.end())
            layerstack::set_row_visible(o, id, false);
    return o;
}

std::vector<int> LayerStackList::SelectedIds() const {
    std::vector<int> ids;
    if (!list) return ids;
    for (int i = ListView_GetNextItem(list, -1, LVNI_SELECTED); i >= 0;
         i = ListView_GetNextItem(list, i, LVNI_SELECTED))
        if (i < (int)listed.size()) ids.push_back(listed[i]);
    return ids;
}

void LayerStackList::Changed() {
    PostMessage(GetParent(list), WM_USER_LAYERSTACK_CHANGED, 0, 0);
}

bool LayerStackList::OnNotify(NMHDR *hdr) {
    if (!list || hdr->hwndFrom != list) return false;
    if (hdr->code == LVN_ITEMCHANGED && !rebuilding) {
        NMLISTVIEW *nm = (NMLISTVIEW *)hdr;
        UINT oldCheck = (nm->uOldState & LVIS_STATEIMAGEMASK) >> 12;
        UINT newCheck = (nm->uNewState & LVIS_STATEIMAGEMASK) >> 12;
        if (oldCheck && newCheck && oldCheck != newCheck &&
            nm->iItem >= 0 && nm->iItem < (int)listed.size()) {
            layerstack::set_row_visible(*order, listed[nm->iItem], newCheck == 2);
            listedHidden = order->hidden;
            Changed();
        }
    } else if (hdr->code == LVN_BEGINDRAG) {
        NMLISTVIEW *nm = (NMLISTVIEW *)hdr;
        if (nm->iItem >= 0 && nm->iItem < (int)listed.size()) {
            dragging = true;
            dragItem = nm->iItem;
            dropIndex = -1;
            SetCapture(list);
            SetCursor(LoadCursor(NULL, IDC_SIZENS));
        }
    }
    return true;
}

void LayerStackList::Step(int delta) {
    std::vector<int> ids = SelectedIds();
    if (ids.empty()) return;
    layerstack::step_rows(*order, hardware, ids, delta);
    listed = layerstack::rows(*order, hardware);
    Rebuild(ids);
    Changed();
}

void LayerStackList::Reset() {
    std::vector<int> ids = SelectedIds();
    layerstack::reset(*order);
    listed = layerstack::rows(*order, hardware);
    Rebuild(ids);
    Changed();
}

// ---- Profiles: layer_profiles.cfg in the Profiles folder ----

static std::string ProfilePath() {
    return S9xGetDirectory(PROFILE_DIR) + SLASH_STR + layerstack::kProfileFile;
}

// fopen takes UTF-8 here (_tfwopen.h), as S9xGetDirectory returns.
std::string LayerStackList::ProfileText() const {
    std::string text;
    FILE *f = fopen(ProfilePath().c_str(), "rb");
    if (!f) return text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    return text;
}

static bool WriteProfileText(const std::string &text) {
    FILE *f = fopen(ProfilePath().c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    return fclose(f) == 0 && ok;
}

void LayerStackList::AttachProfiles(HWND combo, int system) {
    profileCombo = combo;
    profileSystem = system;
    SendMessage(combo, CB_LIMITTEXT, 120, 0);
    FillProfiles("");
}

void LayerStackList::SetProfileSystem(int system) {
    if (system == profileSystem || !profileCombo) return;
    profileSystem = system;
    FillProfiles(ComboName());
}

void LayerStackList::FillProfiles(const std::string &keep) {
    SendMessage(profileCombo, CB_RESETCONTENT, 0, 0);
    for (const layerstack::Profile &p : layerstack::parse_profiles(ProfileText(), profileSystem))
        SendMessage(profileCombo, CB_ADDSTRING, 0, (LPARAM)(const TCHAR *)Utf8ToWide(p.name.c_str()));
    SetWindowText(profileCombo, Utf8ToWide(keep.c_str()));
}

std::string LayerStackList::ComboName() const {
    TCHAR buf[256];
    GetWindowText(profileCombo, buf, 256);
    return layerstack::profile_name(std::string(WideToUtf8(buf)));
}

bool LayerStackList::LoadNamed(const std::string &name) {
    for (const layerstack::Profile &p : layerstack::parse_profiles(ProfileText(), profileSystem)) {
        if (p.name != name) continue;
        std::vector<int> ids = SelectedIds();
        *order = p.order;
        listed = layerstack::rows(*order, hardware);
        Rebuild(ids);
        Changed();
        return true;
    }
    MessageBeep(MB_ICONWARNING);
    return false;
}

void LayerStackList::OnProfileCombo(WORD code) {
    if (code == CBN_DROPDOWN) {
        FillProfiles(ComboName());   // another viewer may have saved since
    } else if (code == CBN_SELCHANGE) {
        int sel = (int)SendMessage(profileCombo, CB_GETCURSEL, 0, 0);
        if (sel < 0) return;
        TCHAR buf[256];
        if (SendMessage(profileCombo, CB_GETLBTEXTLEN, sel, 0) >= 256) return;
        SendMessage(profileCombo, CB_GETLBTEXT, sel, (LPARAM)buf);
        LoadNamed(std::string(WideToUtf8(buf)));
    }
}

void LayerStackList::LoadProfile() {
    LoadNamed(ComboName());
}

void LayerStackList::SaveProfile() {
    HWND owner = GetParent(list);
    std::string name = ComboName();
    if (name.empty()) {
        MessageBox(owner, _L(TEXT("Type a name for the profile first.")),
                   _L(TEXT("Layer stack")), MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!WriteProfileText(layerstack::store_profile(ProfileText(), profileSystem, name, order))) {
        MessageBox(owner, _L(TEXT("Could not write the profile to the Profiles folder.")),
                   _L(TEXT("Layer stack")), MB_OK | MB_ICONERROR);
        return;
    }
    FillProfiles(name);
}

void LayerStackList::DeleteProfile() {
    HWND owner = GetParent(list);
    std::string name = ComboName();
    bool found = false;
    for (const layerstack::Profile &p : layerstack::parse_profiles(ProfileText(), profileSystem))
        found |= p.name == name;
    if (!found) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    TCHAR msg[400];
    _sntprintf(msg, 400, _L(TEXT("Delete the profile \"%s\"?")), (const TCHAR *)Utf8ToWide(name.c_str()));
    msg[399] = 0;
    if (MessageBox(owner, msg, _L(TEXT("Layer stack")), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (!WriteProfileText(layerstack::store_profile(ProfileText(), profileSystem, name, nullptr))) {
        MessageBox(owner, _L(TEXT("Could not write the profile to the Profiles folder.")),
                   _L(TEXT("Layer stack")), MB_OK | MB_ICONERROR);
        return;
    }
    FillProfiles("");
}

// The gap under the cursor: before the item it's over, or after it in the
// item's lower half.
int LayerStackList::DropIndexAt(int y) const {
    int count = (int)listed.size();
    for (int i = 0; i < count; ++i) {
        RECT rc;
        if (!ListView_GetItemRect(list, i, &rc, LVIR_BOUNDS)) continue;
        if (y < (rc.top + rc.bottom) / 2) return i;
    }
    return count;
}

void LayerStackList::FinishDrag(bool apply) {
    if (!dragging) return;
    dragging = false;
    int from = dragItem, to = dropIndex;
    dragItem = dropIndex = -1;
    if (GetCapture() == list) ReleaseCapture();
    InvalidateRect(list, NULL, TRUE);
    if (!apply || from < 0 || from >= (int)listed.size() || to < 0) return;

    // A dragged row that is part of the selection takes the whole selection along,
    // in its order, to land together at the gap.
    std::vector<int> ids = SelectedIds();
    if (std::find(ids.begin(), ids.end(), listed[from]) == ids.end())
        ids.assign(1, listed[from]);
    if (ids.size() == 1 && (to == from || to == from + 1)) return;
    int before = -1;
    for (int i = to; i < (int)listed.size(); ++i)
        if (std::find(ids.begin(), ids.end(), listed[i]) == ids.end()) { before = listed[i]; break; }
    for (int id : ids)
        layerstack::move_row(*order, hardware, id, before);
    listed = layerstack::rows(*order, hardware);
    Rebuild(ids);
    Changed();
}

LRESULT CALLBACK LayerStackList::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR, DWORD_PTR ref) {
    LayerStackList *self = (LayerStackList *)ref;
    switch (msg) {
    case WM_MOUSEMOVE:
        if (self->dragging) {
            int at = self->DropIndexAt((short)HIWORD(lParam));
            if (at != self->dropIndex) {
                self->dropIndex = at;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            SetCursor(LoadCursor(NULL, IDC_SIZENS));
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (self->dragging) {
            self->FinishDrag(true);
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (self->dragging && wParam == VK_ESCAPE) {
            self->FinishDrag(false);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        if (self->dragging && (HWND)lParam != hwnd) self->FinishDrag(false);
        break;
    case WM_PAINT: {
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        int count = (int)self->listed.size();
        if (self->dragging && self->dropIndex >= 0 && count > 0) {
            // The insertion line, at the top of the target row or under the last.
            RECT item, client;
            GetClientRect(hwnd, &client);
            int y;
            if (self->dropIndex < count) {
                ListView_GetItemRect(hwnd, self->dropIndex, &item, LVIR_BOUNDS);
                y = item.top;
            } else {
                ListView_GetItemRect(hwnd, count - 1, &item, LVIR_BOUNDS);
                y = item.bottom - 2;
            }
            if (y < 0) y = 0;
            HDC dc = GetDC(hwnd);
            RECT line = { client.left, y, client.right, y + 2 };
            FillRect(dc, &line, GetSysColorBrush(COLOR_HIGHLIGHT));
            ReleaseDC(hwnd, dc);
        }
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, Proc, 1);
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}
