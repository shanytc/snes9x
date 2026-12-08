#include "LayerStackListWidget.hpp"

#include <QAbstractItemModel>
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

#include "ToolWindows.hpp"
#include "fscompat.h"

namespace
{

/* Re-reads the profile file as the list opens, so a save from the other
 * viewer shows up. */
class ProfileCombo : public QComboBox
{
  public:
    std::function<void()> before_popup;

    void showPopup() override
    {
        if (before_popup)
            before_popup();
        QComboBox::showPopup();
    }
};

QString profile_path()
{
    const std::string dir = S9xGetDirectory(PROFILE_DIR);
    if (dir.empty())
        return {};
    return QString::fromStdString(dir + "/" + layerstack::kProfileFile);
}

} // namespace

LayerStackListWidget::LayerStackListWidget(layerstack::Order *order_, NameFn name_,
                                           int profile_system_, QWidget *parent)
    : QWidget(parent), order(order_), name(name_), profile_system(profile_system_)
{
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    list = new QListWidget;
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setDefaultDropAction(Qt::MoveAction);
    list->setMinimumHeight(list->fontMetrics().height() * 9);
    setControlTip(list, tr("The layers, front first. Drag rows (or use Up/Down) to change which covers which; untick a row to hide it. Ctrl/Shift+click highlights several rows."));
    layout->addWidget(list);

    connect(list, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (rebuilding)
            return;
        const int id = item->data(Qt::UserRole).toInt();
        const bool shown = item->checkState() == Qt::Checked;
        if (layerstack::row_visible(*order, id) == shown)
            return;
        layerstack::set_row_visible(*order, id, shown);
        listed_hidden = order->hidden;
        Q_EMIT changed();
    });

    // Qt moves the item itself; read the new order once the drop has settled.
    QAbstractItemModel *model = list->model();
    connect(model, &QAbstractItemModel::rowsMoved, this, [this] { scheduleRead(); });
    connect(model, &QAbstractItemModel::rowsInserted, this, [this] { scheduleRead(); });
    connect(model, &QAbstractItemModel::rowsRemoved, this, [this] { scheduleRead(); });

    auto buttons = new QHBoxLayout;
    auto up = new QPushButton(tr("Up"));
    auto down = new QPushButton(tr("Down"));
    auto reset_button = new QPushButton(tr("Reset"));
    connect(up, &QPushButton::clicked, this, [this] { step(-1); });
    connect(down, &QPushButton::clicked, this, [this] { step(+1); });
    connect(reset_button, &QPushButton::clicked, this, [this] { reset(); });
    setControlTip(up, tr("Move the highlighted rows one place to the front."));
    setControlTip(down, tr("Move the highlighted rows one place to the back."));
    setControlTip(reset_button, tr("Back to the hardware's order, every row shown."));
    buttons->addWidget(up);
    buttons->addWidget(down);
    buttons->addWidget(reset_button);
    layout->addLayout(buttons);

    layout->addWidget(new QLabel(tr("Layer Stack Profile:")));
    auto profile_row = new QHBoxLayout;
    auto combo = new ProfileCombo;
    combo->setEditable(true);
    combo->setInsertPolicy(QComboBox::NoInsert);
    combo->lineEdit()->setMaxLength(120);
    combo->before_popup = [this] { fillProfiles(comboName()); };
    profile_combo = combo;
    setControlTip(profile_combo, tr("A saved layer order (with its hidden rows). Type a name and Save, or pick one to load it."));
    connect(profile_combo, &QComboBox::textActivated, this,
            [this](const QString &text) { loadNamed(layerstack::profile_name(text.toStdString())); });
    profile_row->addWidget(profile_combo, 1);
    layout->addLayout(profile_row);

    auto profile_buttons = new QHBoxLayout;
    auto save_button = new QPushButton(tr("Save"));
    auto load_button = new QPushButton(tr("Load"));
    auto delete_button = new QPushButton(tr("Delete"));
    connect(save_button, &QPushButton::clicked, this, [this] { saveProfile(); });
    connect(load_button, &QPushButton::clicked, this, [this] { loadNamed(comboName()); });
    connect(delete_button, &QPushButton::clicked, this, [this] { deleteProfile(); });
    setControlTip(save_button, tr("Save the current order under the typed name."));
    setControlTip(load_button, tr("Load the named order."));
    setControlTip(delete_button, tr("Delete the named order."));
    profile_buttons->addWidget(save_button);
    profile_buttons->addWidget(load_button);
    profile_buttons->addWidget(delete_button);
    layout->addLayout(profile_buttons);

    fillProfiles("");
}

void LayerStackListWidget::sync(const std::vector<int> &hw, int mode_)
{
    hardware = hw;
    const std::vector<int> rows = layerstack::rows(*order, hardware);
    if (rows == listed && mode_ == mode && order->hidden == listed_hidden)
        return;
    mode = mode_;
    const std::vector<int> keep = selectedIds();
    listed = rows;
    rebuild(keep);
}

void LayerStackListWidget::rebuild(const std::vector<int> &select_ids)
{
    rebuilding = true;
    list->clear();
    bool current = false;
    for (int id : listed)
    {
        auto item = new QListWidgetItem(tr(name(id, mode)));
        item->setData(Qt::UserRole, id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable |
                       Qt::ItemIsDragEnabled);
        item->setCheckState(layerstack::row_visible(*order, id) ? Qt::Checked : Qt::Unchecked);
        list->addItem(item);
        if (std::find(select_ids.begin(), select_ids.end(), id) != select_ids.end())
        {
            if (!current)
                list->setCurrentItem(item); // the first of them takes the focus
            current = true;
            item->setSelected(true);
        }
    }
    listed_hidden = order->hidden;
    rebuilding = false;
}

layerstack::Order LayerStackListWidget::highlightedOrder() const
{
    layerstack::Order o = *order;
    const std::vector<int> ids = selectedIds();
    if (ids.empty())
        return o;
    for (int id = 0; id < o.count; id++)
        if (std::find(ids.begin(), ids.end(), id) == ids.end())
            layerstack::set_row_visible(o, id, false);
    return o;
}

/* The selected rows, top to bottom. */
std::vector<int> LayerStackListWidget::selectedIds() const
{
    std::vector<int> ids;
    for (int i = 0; i < list->count(); i++)
        if (list->item(i)->isSelected())
            ids.push_back(list->item(i)->data(Qt::UserRole).toInt());
    return ids;
}

void LayerStackListWidget::scheduleRead()
{
    if (rebuilding || read_pending)
        return;
    read_pending = true;
    QTimer::singleShot(0, this, [this] {
        read_pending = false;
        readDroppedOrder();
    });
}

/* A drag moves the selected rows: take the list's new order as the user's,
 * back to front through move_row. */
void LayerStackListWidget::readDroppedOrder()
{
    if (rebuilding)
        return;
    std::vector<int> now;
    for (int i = 0; i < list->count(); i++)
        now.push_back(list->item(i)->data(Qt::UserRole).toInt());
    if (now == listed)
        return;
    std::vector<int> a = now, b = listed;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    if (a != b)
        return; // mid-drop; a later model signal reads it again

    const std::vector<int> keep = selectedIds();
    int before = -1;
    for (auto it = now.rbegin(); it != now.rend(); ++it)
    {
        layerstack::move_row(*order, hardware, *it, before);
        before = *it;
    }
    listed = layerstack::rows(*order, hardware);
    rebuild(keep);
    Q_EMIT changed();
}

void LayerStackListWidget::step(int delta)
{
    const std::vector<int> ids = selectedIds();
    if (ids.empty())
        return;
    layerstack::step_rows(*order, hardware, ids, delta);
    listed = layerstack::rows(*order, hardware);
    rebuild(ids);
    Q_EMIT changed();
}

void LayerStackListWidget::reset()
{
    const std::vector<int> ids = selectedIds();
    layerstack::reset(*order);
    listed = layerstack::rows(*order, hardware);
    rebuild(ids);
    Q_EMIT changed();
}

/* ---- Profiles: layer_profiles.cfg in the Profiles folder ---------------- */

std::string LayerStackListWidget::profileText() const
{
    QFile file(profile_path());
    if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll().toStdString();
}

bool LayerStackListWidget::writeProfileText(const std::string &text) const
{
    QFile file(profile_path());
    if (file.fileName().isEmpty() || !file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool ok = file.write(text.data(), (qint64)text.size()) == (qint64)text.size();
    return file.flush() && ok;
}

std::string LayerStackListWidget::comboName() const
{
    return layerstack::profile_name(profile_combo->currentText().toStdString());
}

void LayerStackListWidget::setProfileSystem(int system)
{
    if (system == profile_system)
        return;
    profile_system = system;
    fillProfiles(comboName());
}

void LayerStackListWidget::fillProfiles(const std::string &keep)
{
    const QSignalBlocker blocker(profile_combo);
    profile_combo->clear();
    for (const layerstack::Profile &profile : layerstack::parse_profiles(profileText(), profile_system))
        profile_combo->addItem(QString::fromStdString(profile.name));
    profile_combo->setCurrentIndex(-1);
    profile_combo->setEditText(QString::fromStdString(keep));
}

bool LayerStackListWidget::loadNamed(const std::string &profile)
{
    for (const layerstack::Profile &p : layerstack::parse_profiles(profileText(), profile_system))
    {
        if (p.name != profile)
            continue;
        const std::vector<int> ids = selectedIds();
        *order = p.order;
        listed = layerstack::rows(*order, hardware);
        rebuild(ids);
        Q_EMIT changed();
        return true;
    }
    QApplication::beep();
    return false;
}

void LayerStackListWidget::saveProfile()
{
    const std::string profile = comboName();
    if (profile.empty())
    {
        QMessageBox::information(this, tr("Layer stack"), tr("Type a name for the profile first."));
        return;
    }
    if (!writeProfileText(layerstack::store_profile(profileText(), profile_system, profile, order)))
    {
        QMessageBox::warning(this, tr("Layer stack"),
                             tr("Could not write the profile to the Profiles folder."));
        return;
    }
    fillProfiles(profile);
}

void LayerStackListWidget::deleteProfile()
{
    const std::string profile = comboName();
    bool found = false;
    for (const layerstack::Profile &p : layerstack::parse_profiles(profileText(), profile_system))
        found |= p.name == profile;
    if (!found)
    {
        QApplication::beep();
        return;
    }
    if (QMessageBox::question(this, tr("Layer stack"),
                              tr("Delete the profile \"%1\"?").arg(QString::fromStdString(profile))) !=
        QMessageBox::Yes)
        return;
    if (!writeProfileText(layerstack::store_profile(profileText(), profile_system, profile, nullptr)))
    {
        QMessageBox::warning(this, tr("Layer stack"),
                             tr("Could not write the profile to the Profiles folder."));
        return;
    }
    fillProfiles("");
}
