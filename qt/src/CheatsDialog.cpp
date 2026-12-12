#include "CheatsDialog.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#include "ToolWindows.hpp"
#include "fscompat.h"

#include <QMessageBox>
#include <QDir>
#include <QtEvents>

static const auto desired_flags = Qt::ItemFlag::ItemIsUserCheckable |
                                  Qt::ItemFlag::ItemIsEnabled |
                                  Qt::ItemFlag::ItemIsSelectable |
                                  Qt::ItemFlag::ItemIsDragEnabled;

CheatsDialog::CheatsDialog(QWidget *parent, EmuApplication *app_)
    : QDialog(parent), app(app_)
{
    setupUi(this);

    setControlTip(treeWidget_cheats, tr("This game's cheats. Tick to turn one on; double-click one to edit it below."));
    setControlTip(lineEdit_code, tr("A Game Genie or Pro Action Replay code, or an address and value such as 7E0DBF=63. Join several codes with + to make one cheat."));
    setControlTip(lineEdit_description, tr("A name for the cheat."));
    setControlTip(pushButton_add, tr("Add the code below as a new cheat."));
    setControlTip(pushButton_update, tr("Change the selected cheat to the code and description below."));
    setControlTip(pushButton_remove, tr("Delete the selected cheat."));
    setControlTip(pushButton_remove_all, tr("Delete every cheat of this game."));
    setControlTip(pushButton_check_database, tr("Look this game up in the cheat database and add its cheats."));

    connect(pushButton_add, &QPushButton::clicked, [&] { addCode(); });
    connect(pushButton_remove, &QPushButton::clicked, [&] { removeCode(); });
    connect(pushButton_remove_all, &QPushButton::clicked, [&] { removeAll(); });
    connect(pushButton_check_database, &QPushButton::clicked, [&] { searchDatabase(); });
    connect(pushButton_update, &QPushButton::clicked, [&] { updateCurrent(); });

    treeWidget_cheats->header()->setSectionResizeMode(QHeaderView::ResizeToContents);

    connect(treeWidget_cheats, &QTreeWidget::itemChanged, [&](QTreeWidgetItem *item, int column) {
        if (column != 0)
            return;

        auto index = treeWidget_cheats->indexOfTopLevelItem(item);

        if (item->checkState(0) == Qt::Checked)
            app->enableCheat(index);
        else
            app->disableCheat(index);
    });

    connect(treeWidget_cheats, &QTreeWidget::itemDoubleClicked, [&](QTreeWidgetItem *item, int column) {
        lineEdit_description->setText(item->text(1));
        lineEdit_code->setText(item->text(2));
    });

    treeWidget_cheats->setDragEnabled(true);
    treeWidget_cheats->setDragDropMode(QAbstractItemView::DragDropMode::DragDrop);
    treeWidget_cheats->setDefaultDropAction(Qt::DropAction::MoveAction);

    connect(treeWidget_cheats->model(), &QAbstractItemModel::rowsRemoved, [&](const QModelIndex &parent, int first, int last) {
        if (ignore_movement)
            return;
        row_removed = first;
    });

    connect(treeWidget_cheats->model(), &QAbstractItemModel::rowsInserted, [&](const QModelIndex &parent, int first, int last) {
        if (ignore_movement)
            return;
        app->moveCheat(row_removed, first);
    });

    if (app->config->cheat_dialog_width != 0)
        resize(app->config->cheat_dialog_width, app->config->cheat_dialog_height);
}

void CheatsDialog::showEvent(QShowEvent *event)
{
    refreshList();
    QDialog::showEvent(event);
}

void CheatsDialog::addCode()
{
    auto description = lineEdit_description->text().toStdString();
    auto code = lineEdit_code->text().toStdString();

    if (description.empty())
        description = tr("No description").toStdString();

    if (!app->addCheat(description, code))
    {
        QMessageBox::information(this, tr("Invalid Cheat"), tr("The cheat you entered was not valid."));
        return;
    }

    refreshList();
    treeWidget_cheats->setTreePosition(treeWidget_cheats->topLevelItemCount() - 1);
}

void CheatsDialog::removeCode()
{
    if (!treeWidget_cheats->currentIndex().isValid())
        return;

    ignore_movement = true;
    auto index = treeWidget_cheats->currentIndex().row();
    app->deleteCheat(index);
    auto item = treeWidget_cheats->takeTopLevelItem(index);
    delete item;
    ignore_movement = false;
}

void CheatsDialog::disableAll()
{
    app->disableAllCheats();
    refreshList();
}

void CheatsDialog::removeAll()
{
    treeWidget_cheats->clear();
    app->deleteAllCheats();
}

void CheatsDialog::searchDatabase()
{
    // Without a cheat folder this is the ROM's, which the emulation thread knows.
    std::string cheat_dir;
    app->emu_thread->runOnThread([&] { cheat_dir = S9xGetDirectory(CHEAT_DIR); }, true);

    std::initializer_list<std::string> dirs =
    {
        EmuConfig::findConfigDir(),
        QGuiApplication::applicationDirPath().toStdString(),
#ifdef __APPLE__
        // Inside a bundle applicationDirPath() is Contents/MacOS, and the
        // database is installed alongside the other bundle resources.
        QDir(QGuiApplication::applicationDirPath())
            .absoluteFilePath("../Resources").toStdString(),
#endif
        cheat_dir,
        "/usr/share/snes9x",
        "/usr/local/share/snes9x"
    };

    for (auto &path : dirs)
    {
        auto filename = QDir(QString::fromStdString(path)).absoluteFilePath("cheats.bml").toStdString();
        auto result = app->tryImportCheats(filename);
        if (result == 0)
        {
            refreshList();
            return;
        }

        if (result == -1)
            continue;

        if (result == -2)
        {
            QMessageBox::information(this, tr("No Cheats Found"), tr("No cheats for the current game were found in the database."));
            return;
        }
    }

    QMessageBox::information(this, tr("Unable to Open Cheats Database"), tr("cheats.bml was not found."));
}

void CheatsDialog::updateCurrent()
{
    if (!treeWidget_cheats->currentIndex().isValid())
        return;

    auto description = lineEdit_description->text().toStdString();
    auto code = lineEdit_code->text().toStdString();
    auto index = treeWidget_cheats->currentIndex().row();

    if (description.empty())
        description = tr("No description").toStdString();

    auto validated = app->validateCheat(code);
    if (validated.empty())
    {
        QMessageBox::information(this, tr("Invalid Cheat"), tr("The cheat you entered was not valid."));
        return;
    }

    app->modifyCheat(index, description, validated);

    treeWidget_cheats->currentItem()->setText(1, lineEdit_description->text());
    treeWidget_cheats->currentItem()->setText(2, QString::fromStdString(validated));
}

void CheatsDialog::refreshList()
{
    treeWidget_cheats->clear();

    QList<QTreeWidgetItem *> items;

    auto clist = app->getCheatList();
    for (const auto &[enabled, name, cheat]: clist)
    {
        auto i = new QTreeWidgetItem();
        i->setCheckState(0, enabled ? Qt::Checked : Qt::Unchecked);
        i->setText(1, QString::fromStdString(name));
        i->setText(2, QString::fromStdString(cheat));
        i->setFlags(i->flags() & ~Qt::ItemFlag::ItemIsDropEnabled);
        items.push_back(i);
    }

    ignore_movement = true;
    treeWidget_cheats->insertTopLevelItems(0, items);
    ignore_movement = false;
}

void CheatsDialog::resizeEvent(QResizeEvent *event)
{
    if (!isWindow()) // a Tool Window tab
        return;
    app->config->cheat_dialog_width = event->size().width();
    app->config->cheat_dialog_height = event->size().height();
}