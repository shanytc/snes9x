#ifndef CLAYERSTACKLIST_H
#define CLAYERSTACKLIST_H

#include <windows.h>
#include <string>
#include <vector>
#include "../common/video/layer_stack.hpp"

// Posted to the dialog when the order or a row's checkbox changes.
#define WM_USER_LAYERSTACK_CHANGED  (WM_USER + 0x202)

// The tilemap viewers' priority list: a checkbox ListView of layerstack rows
// that the user drags (or steps with Up/Down) into a new order. Several rows
// can be selected and moved together.
class LayerStackList {
public:
    typedef const char *(*NameFn)(int id, int mode);

    void Attach(HWND list, layerstack::Order *order);
    void Detach();
    // Relists when the mode's rows, their names or their checkboxes changed.
    void Sync(const std::vector<int> &hardware, NameFn name, int mode);
    // WM_NOTIFY from the list; true when it was ours.
    bool OnNotify(NMHDR *hdr);
    void Step(int delta);   // the selected rows, -1 forward / +1 back
    void Reset();
    // The order with only the highlighted rows shown (all of it with none highlighted).
    layerstack::Order HighlightedOrder() const;

    // Saved orders in the Profiles folder: an editable combo of names for
    // `system` (layerstack::ProfileSystem).
    void AttachProfiles(HWND combo, int system);
    // Lists `system`'s profiles from now on (GB vs GBC as the game changes).
    void SetProfileSystem(int system);
    void OnProfileCombo(WORD code);   // picking a name loads it
    void SaveProfile();
    void LoadProfile();
    void DeleteProfile();

private:
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void Rebuild(const std::vector<int> &selectIds);
    std::vector<int> SelectedIds() const;
    int DropIndexAt(int y) const;
    void FinishDrag(bool apply);
    void Changed();
    std::string ProfileText() const;
    std::string ComboName() const;
    void FillProfiles(const std::string &keep);
    bool LoadNamed(const std::string &name);

    HWND profileCombo = NULL;
    int profileSystem = 0;
    HWND list = NULL;
    layerstack::Order *order = nullptr;
    std::vector<int> hardware;
    std::vector<int> listed;   // row id per item
    NameFn name = nullptr;
    int mode = -1;
    uint32_t listedHidden = 0;
    bool rebuilding = false;
    bool dragging = false;
    int dragItem = -1;
    int dropIndex = -1;        // insert before this item; == count for the end
};

#endif
