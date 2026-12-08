#pragma once
#include <QObject>
#include <QPointer>
#include <QWidget>
#include <string>

class EmuMainWindow;
class EmuApplication;
class QAction;
class QMenu;
class QTabWidget;

/* Every tool window comes from one table (ToolWindows.cpp). The Tools menu,
 * the tool shortcuts, the tabbed Tool Window and reopening at launch all read
 * it, so a tool is added or removed there. win32's tool_windows.cpp is the model. */
class ToolWindows : public QObject
{
  public:
    enum Tool
    {
        CheatEditor,
        TileViewer,
        TilemapViewer,
        SpriteViewer,
        GBTileViewer,
        GBTilemapViewer,
        GBSpriteViewer,
        HexEditor,
        LuaScripting,
        Count
    };

    ToolWindows(EmuMainWindow *main_window, EmuApplication *app);
    ~ToolWindows() override;

    // For EmuConfig: the tool's config name, and which settings it has.
    static const char *configKey(int tool);
    static bool dockable(int tool);
    static bool keepsPlace(int tool); // false: the tool keeps its own place (Lua)

    QMenu *createMenu();                     // the Tools menu
    void show(int tool);                     // opens it, or brings it forward
    void raise(int tool);                    // the same, without opening its Tool Window tab group
    bool shortcut(const std::string &name);  // a Tool* shortcut; false when not one
    void close(int tool);
    void adopt(QWidget *window);             // a tool window made elsewhere: the right owner
    void startup();                          // marks last session's tools to reopen
    void gameChanging();                     // before a load: the old game's frozen bytes go
    void contentChanged();                   // after a load: opens the tools that waited for it
    void shutdown();                         // at exit: notes what is open, then closes it all
    void updateOwners();                     // Always on Top changed

  protected:
    bool eventFilter(QObject *object, QEvent *event) override;

  private:
    struct State
    {
        QPointer<QWidget> widget;
        bool docked = false;
        bool pending = false; // reopens once what it shows is loaded
        Qt::WindowFlags float_flags;
        QPoint float_pos;     // a tool keeping its own place: where it floated
        QSize float_size;
        bool float_pos_valid = false;
    };

    QWidget *owner() const;
    bool available(int t) const;
    bool opensQuietly(int t) const;
    bool inToolWindow(int t) const;
    bool isOpen(int t) const;
    QWidget *window(int t) const;
    QWidget *create(int t);
    void openOne(int t, bool activate);
    void showTool(int t, bool activate);
    void openToolWindow();
    void openPending();
    void toggleInToolWindow(int t);

    void savePlace(int t);
    void restorePlace(int t);
    void bringUp(QWidget *w, bool activate);

    void ensureHost(QWidget *first);
    void dock(int t, bool activate);
    void undock(int t);
    void closeHostIfEmpty();
    void hostClosing();
    void tabMenu(const QPoint &position);
    void cycleTabs(int step);
    bool tabBefore(int a, int b) const;
    void saveTabOrder();
    int toolOf(QWidget *w) const;

    EmuMainWindow *main_window;
    EmuApplication *app;
    State state[Count];
    QPointer<QWidget> host;     // the Tool Window
    QPointer<QTabWidget> tabs;
    QMenu *tabs_menu = nullptr; // Tool Window Tabs: its checks toggle with the menu kept open
    bool moving = false;        // our own reparenting: its hide events aren't a close
    bool closing_host = false;
};
