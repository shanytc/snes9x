#pragma once
#include <QObject>
#include <QPointer>
#include <QWidget>
#include <climits>
#include <memory>
#include <string>
#include <vector>

class EmuMainWindow;
class EmuApplication;
class QAction;
class QMenu;
class QTabWidget;

/* Hover help on a tool's control; Tools > Show Tooltips turns them all off. */
void setControlTip(QWidget *widget, const QString &text);

/* Every tool window comes from one table (ToolWindows.cpp). The Tools menu,
 * the tool shortcuts, the Tool Windows and reopening at launch all read it, so
 * a tool is added or removed there. The Tool Window Manager sets up the Tool
 * Windows; a tool ticked in several runs a copy in each. win32's
 * tool_windows.cpp is the model. */
class ToolWindows : public QObject
{
  public:
    enum Tool
    {
        CheatEditor,
        CheatSearch,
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
    static int toolByKey(const std::string &key); // -1: none
    static bool dockable(int tool);
    static bool keepsPlace(int tool); // false: the tool keeps its own place (Lua)
    static bool singleInstance(int tool); // one place only: the cheat list, the Lua window

    QMenu *createMenu();                     // the Tools menu
    void show(int tool);                     // opens it, or brings it forward
    void raise(int tool);                    // the same, without opening its Tool Window's other tabs
    bool shortcut(const std::string &name);  // a Tool* shortcut; false when not one
    bool owns(const QWidget *w) const;       // w is in a Tool Window or a tool's own window
    void close(int tool);                    // every copy
    void adopt(QWidget *window);             // a tool window made elsewhere: the right owner
    void startup();                          // marks last session's tools to reopen
    void gameChanging();                     // before a load: the old game's frozen bytes go
    void contentChanged();                   // after a load: opens the tools that waited for it
    void shutdown();                         // at exit: notes what is open, then closes it all
    void updateOwners();                     // Always on Top changed

  protected:
    bool eventFilter(QObject *object, QEvent *event) override;

  private:
    static const int kMaxHosts = 8; // EmuConfig::max_tool_windows

    // A Tool Window: a tabbed window holding the tools the manager put in it.
    struct Host
    {
        QString name;              // empty: "Tabbed Window #n"
        std::vector<int> tools;    // its tools, in tab order
        int x = INT_MIN, y = INT_MIN, width = 0, height = 0;
        int front = -1;            // the tool in front
        bool open = false;         // open when the emulator last closed
        std::vector<int> pending;  // its tools that open once what they show is loaded
        QPointer<QWidget> window;
        QPointer<QTabWidget> tabs;
        bool closing = false;
        bool batch = false;        // opening several tabs: none comes forward until all are in
    };

    // One open copy of a tool: its own window, or a tab of a Tool Window.
    struct Instance
    {
        int tool = 0;
        Host *host = nullptr; // null: its own window
        QPointer<QWidget> widget;
        Qt::WindowFlags float_flags;
        QPoint float_pos;     // a tool keeping its own place: where it floated
        QSize float_size;
        bool float_pos_valid = false;
    };

    QWidget *owner() const;
    bool available(int t) const;
    bool opensQuietly(int t) const;

    int hostIndex(const Host *h) const;
    Host *hostAt(int index) const;
    QString defaultHostName(int index) const;
    QString hostName(const Host *h, bool numbered = false) const;
    std::vector<Host *> hostsOf(int t) const;
    Host *hostOfWindow(const QWidget *window) const;
    Host *hostUnder(const QPoint &global_position) const;
    void loadHosts();   // from EmuConfig
    void storeHosts();  // to EmuConfig

    Instance *find(int t, const Host *h) const; // its copy there (null host: its own window)
    std::vector<Instance *> copiesOf(int t) const;
    Instance *instanceOf(const QWidget *w) const;
    bool isOpen(const Instance *s) const;
    Instance *track(int t, QWidget *w);
    Instance *create(int t);
    void closeInstance(Instance *s);

    void openOwn(int t, bool activate);
    Instance *openIn(Host *h, int t, bool activate);
    void openHost(Host *h, int clicked, bool activate);
    void showTool(int t, bool activate);
    void openToolWindows();
    void openPending();

    void savePlace(Instance *s);
    void restorePlace(Instance *s);
    void bringUp(QWidget *w, bool activate);

    void ensureHost(Host *h, QWidget *first);
    void dock(Instance *s, Host *h, bool activate);
    void undock(Instance *s);
    void removeTab(Instance *s);
    void closeHostIfEmpty(Host *h);
    void hostClosing(Host *h);
    void moveTo(Instance *s, Host *to, bool activate);
    void moveOut(Instance *s);
    void tabMenu(Host *h, const QPoint &position);
    void cycleTabs(Host *h, int step);
    void saveTabOrder(Host *h);
    void updateHostTitle(Host *h);
    bool anyHost() const;
    bool tabBarEvent(Host *h, QEvent *event);

    void manager(); // Tools > Tool Window Manager
    void syncTool(int t);

    EmuMainWindow *main_window;
    EmuApplication *app;
    std::vector<std::unique_ptr<Host>> hosts; // never empty
    std::vector<std::unique_ptr<Instance>> instances;
    bool own_pending[Count] = {}; // a tool in no Tool Window, to reopen once it can show something
    bool moving = false;          // our own reparenting: its hide events aren't a close
    // A tab dragged out of its bar: dropped on another Tool Window, it moves there.
    Host *drag_host = nullptr;
    QPoint drag_from;
    bool drag_far = false;
    bool order_dirty = false;     // a tab moved: the config file is written when it is let go
};
