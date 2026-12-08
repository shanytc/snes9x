#pragma once
#include <QWidget>
#include <string>
#include <vector>

#include "common/video/layer_stack.hpp"

class QComboBox;
class QListWidget;
class QPushButton;

/* The tilemap viewers' priority list: layerstack rows as checkable items the
 * user drags (or steps with Up/Down) into a new order, several at once if
 * several are selected, plus named profiles
 * kept in the Profiles folder. Mirrors win32's CLayerStackList; the window
 * owns the Order and re-renders on changed(). */
class LayerStackListWidget : public QWidget
{
    Q_OBJECT

  public:
    using NameFn = const char *(*)(int id, int mode);

    /* `profile_system` is a layerstack::ProfileSystem. */
    LayerStackListWidget(layerstack::Order *order, NameFn name, int profile_system,
                         QWidget *parent = nullptr);

    /* Lists `system`'s profiles from now on (GB vs GBC as the game changes). */
    void setProfileSystem(int system);

    /* Relists when the mode's rows, their names or their checkboxes changed,
     * so a per-frame refresh doesn't fight a drag or the selection. */
    void sync(const std::vector<int> &hardware, int mode);

    /* The order with only the highlighted rows shown (all of it with none highlighted). */
    layerstack::Order highlightedOrder() const;

  Q_SIGNALS:
    void changed(); // the order or a checkbox

  private:
    void rebuild(const std::vector<int> &select_ids);
    std::vector<int> selectedIds() const;
    void readDroppedOrder();
    void scheduleRead();
    void step(int delta);
    void reset();

    std::string profileText() const; // the file, empty when there is none
    bool writeProfileText(const std::string &text) const;
    std::string comboName() const;
    void fillProfiles(const std::string &keep);
    bool loadNamed(const std::string &name);
    void saveProfile();
    void deleteProfile();

    layerstack::Order *order;
    NameFn name;
    int profile_system;
    std::vector<int> hardware;
    std::vector<int> listed; // row id per item
    int mode = -1;
    uint32_t listed_hidden = 0;
    bool rebuilding = false;
    bool read_pending = false;

    QListWidget *list = nullptr;
    QComboBox *profile_combo = nullptr;
};
