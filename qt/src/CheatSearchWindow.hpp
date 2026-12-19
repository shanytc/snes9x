#pragma once
#include <QAbstractTableModel>
#include <QTableView>
#include <QTimer>
#include <QWidget>
#include <cstdint>
#include <functional>
#include <vector>

class EmuApplication;
class EmuMainWindow;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class CheatSearchWindow;

/* The results list: one row per address still matching, read from a copy of
 * the cheat RAM the window takes on the emulation thread. */
class CheatSearchModel : public QAbstractTableModel
{
  public:
    explicit CheatSearchModel(CheatSearchWindow *window);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    void reset();          // the address list was rebuilt
    void valuesChanged();  // the same rows, new values
    void layoutAboutToChange() { Q_EMIT layoutAboutToBeChanged(); }
    void layoutDone() { Q_EMIT layoutChanged(); }

  private:
    CheatSearchWindow *window;
};

/* Typing an address jumps to it, as win32's list does. */
class CheatSearchView : public QTableView
{
  public:
    using QTableView::QTableView;
    std::function<void(const QString &)> on_find;
    std::function<void()> on_delete;
    void keyboardSearch(const QString &search) override;

  protected:
    void keyPressEvent(QKeyEvent *event) override;
};

/* Tools > Cheat Search, win32's dialog: narrow RAM down by comparing it with
 * its previous values, an entered value or another address, then make cheats
 * or on-screen watches of what is left. */
class CheatSearchWindow : public QWidget
{
  public:
    CheatSearchWindow(EmuMainWindow *main_window, EmuApplication *app);
    ~CheatSearchWindow() override;

    /* A game was loaded: the next opening starts a new search from its RAM. */
    static void gameLoaded();

    /* The Hex Editor's Add Watch: `size` bytes at cheat-search address `flat` on the game
     * screen (format 1 unsigned, 2 signed, 3 hex); false: all slots are in use. */
    static bool addWatchAt(EmuApplication *app, int flat, int size, int format);
    /* The Hex Editor's Add Cheat: Cheat Details for `size` bytes at cheat address
     * `address`, which hold `value` now. */
    static void addCheatDialog(QWidget *parent, EmuApplication *app, uint32_t address, int size, uint32_t value);

    // For the model.
    int addressAt(int row) const { return row >= 0 && row < (int)addrs.size() ? addrs[row] : -1; }
    int resultCount() const { return (int)addrs.size(); }
    QString addressText(int addr) const;
    QString valueText(int addr, bool current) const;

  protected:
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

  private:
    struct Snapshot
    {
        std::vector<uint8_t> ram, sram, iram;     // the RAM now
        std::vector<uint8_t> cram, csram, ciram;  // as of the last search
        uint32_t ram_size = 0, sram_size = 0, iram_size = 0;
        bool have_ram = false, have_sram = false, have_iram = false;
        bool gb_mode = false;
    };

    void onCore(const std::function<void()> &function);
    void takeSnapshot();
    void buildIndex();
    void sortIndex();
    void updateTitle();
    void afterListChange();
    void readControls();
    void updateSelectionButtons();
    void clearSelection();
    std::vector<int> selectedAddresses() const;
    int valueOf(int addr, bool current) const;
    bool addressLive(int addr) const;
    void checkGame();

    void search();
    void resetSearch();
    void addCheat();
    void addWatch();
    void copyAddress();
    void maskSelected();
    void showMaskDialog();
    void clearWatches();
    void loadWatches();
    void saveWatches();
    void acceptAndClose();
    void showContextMenu(const QPoint &pos);
    void findAddress(const QString &text);
    void sortBy(int column);
    static void refreshCheatEditors();

    EmuMainWindow *main_window;
    EmuApplication *app;
    Snapshot snap;
    std::vector<int> addrs;
    CheatSearchModel *model;
    CheatSearchView *view;
    QTimer timer;

    QPushButton *add_button;
    QPushButton *watch_button;
    QRadioButton *comparison[6];
    QRadioButton *compare_to[3];   // previous value, entered value, entered address
    QRadioButton *data_type[3];    // unsigned, signed, hexadecimal
    QRadioButton *data_size[4];
    QLabel *enter_label;
    QLineEdit *enter_value;
};
