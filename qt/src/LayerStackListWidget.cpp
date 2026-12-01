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
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setDefaultDropAction(Qt::MoveAction);
    list->setMinimumHeight(list->fontMetrics().height() * 9);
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
    const int keep = selectedId();
    listed = rows;
    rebuild(keep);
}

void LayerStackListWidget::rebuild(int select_id)
{
    rebuilding = true;
    list->clear();
    for (int id : listed)
    {
        auto item = new QListWidgetItem(tr(name(id, mode)));
        item->setData(Qt::UserRole, id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable |
                       Qt::ItemIsDragEnabled);
        item->setCheckState(layerstack::row_visible(*order, id) ? Qt::Checked : Qt::Unchecked);
        list->addItem(item);
        if (id == select_id)
            list->setCurrentItem(item);
    }
    listed_hidden = order->hidden;
    rebuilding = false;
}

int LayerStackListWidget::selectedId() const
{
    const QListWidgetItem *item = list->currentItem();
    return item ? item->data(Qt::UserRole).toInt() : -1;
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

/* A drag moves one row: find it, then put it in front of its new neighbour
 * through move_row, which makes the order the user's. */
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

    for (size_t at = 0; at < now.size(); at++)
    {
        const int id = now[at];
        std::vector<int> before_drop = listed, after_drop = now;
        before_drop.erase(std::find(before_drop.begin(), before_drop.end(), id));
        after_drop.erase(after_drop.begin() + at);
        if (before_drop != after_drop)
            continue;
        layerstack::move_row(*order, hardware, id, at + 1 < now.size() ? now[at + 1] : -1);
        listed = layerstack::rows(*order, hardware);
        rebuild(id);
        Q_EMIT changed();
        return;
    }
    rebuild(selectedId()); // not a single move: show the order as it stands
}

void LayerStackListWidget::step(int delta)
{
    const int id = selectedId();
    if (id < 0)
        return;
    layerstack::step_row(*order, hardware, id, delta);
    listed = layerstack::rows(*order, hardware);
    rebuild(id);
    Q_EMIT changed();
}

void LayerStackListWidget::reset()
{
    const int id = selectedId();
    layerstack::reset(*order);
    listed = layerstack::rows(*order, hardware);
    rebuild(id);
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
        const int id = selectedId();
        *order = p.order;
        listed = layerstack::rows(*order, hardware);
        rebuild(id);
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
