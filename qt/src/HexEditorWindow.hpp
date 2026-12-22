#pragma once
#include "PPUViewerWindow.hpp"

#include <QAbstractScrollArea>
#include <cstdint>
#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
struct S9xMemDomain;

/* The grid of Tools > Hex Editor: offsets, bytes and characters of one memory
 * domain (memdomains.h), with a cursor, a selection and in-place editing. Every
 * memory access goes through run_on_core, on the emulation thread. */
class HexView : public QAbstractScrollArea
{
    Q_OBJECT

  public:
    explicit HexView(QWidget *parent = nullptr);

    std::function<void(const std::function<void()> &)> run_on_core;
    std::function<void()> on_status;    // the cursor, selection or domain changed
    std::function<void()> on_goto;      // the context menu's Go To...
    // Add Cheat... (cheat address, 1-4 bytes, their value now) and Add Watch (false: no slot free).
    std::function<void(uint32_t address, int size, uint32_t value)> on_add_cheat;
    std::function<bool(int flat, int size)> on_add_watch;

    void setDomain(int system, int domain);
    void setColumns(int columns);
    void setShowCharacters(bool show);
    void setHighDensity(bool dense);
    void setShowTooltips(bool show);
    // Off: the domain as it is now stays on screen until refresh().
    void setLive(bool live);
    void refresh();
    void gotoOffset(uint32_t offset);
    bool find(const std::vector<uint8_t> &needle, bool forward);
    void setMessage(const QString &text);
    QString statusText() const;

  protected:
    bool event(QEvent *event) override;
    bool viewportEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

  private:
    void onCore(const std::function<void()> &function);
    const S9xMemDomain *liveDomain() const; // emulation thread
    void takeCopy();
    void reload();
    std::vector<uint8_t> readRange(uint32_t first, uint32_t count);
    void writeByte(uint32_t offset, uint8_t value);
    void moveCursor(int64_t to, bool extend);
    void ensureVisible(uint32_t offset);
    void updateMetrics();
    void updateScroll();
    bool hitTest(const QPoint &position, uint32_t *offset, bool *text) const;
    void copySelection();
    void freezeSelection(bool freeze);
    void unfreezeAll();
    int visibleRows() const;
    int hexX() const;
    int textX() const;
    uint32_t selectionFirst() const { return anchor < cursor ? anchor : cursor; }
    uint32_t selectionLast() const { return anchor < cursor ? cursor : anchor; }

    int system = -1, domain = -1;
    uint32_t size = 0, laid_out_size = 0xffffffff;
    bool writable = false;
    bool live = true;
    std::vector<uint8_t> copy;              // not live: the domain as it was
    uint32_t view_start = 0;                // the rows read: bytes and frozen marks
    std::vector<uint8_t> view_bytes, view_frozen;
    int cursor_value = -1;

    int columns = 16;
    bool show_chars = true, dense = false, tooltips = true;

    uint32_t cursor = 0, anchor = 0;
    bool text_side = false;
    int pending = -1;                       // a typed high nibble waiting for the low one
    QString message;

    int char_w = 8, row_h = 16, ascent = 12, addr_digits = 4;
};

/* Tools > Hex Editor: a memory domain picked from the list, Go to, Find, and
 * the grid. Auto update off keeps the bytes it showed, as the viewers do. */
class HexEditorWindow : public PPUViewerWindow
{
    Q_OBJECT

  public:
    HexEditorWindow(EmuMainWindow *parent, EmuApplication *app);
    void contentChanged(); // a game loaded: its memory list

  protected:
    void refresh() override;

  private:
    void fillDomains();
    void gotoAddress();
    void find(bool forward);
    void showStatus();

    struct DomainRef
    {
        int system, domain;
    };
    std::vector<DomainRef> domain_refs;
    DomainRef current = { -1, -1 };

    QComboBox *domain_combo = nullptr;
    QLineEdit *goto_edit = nullptr;
    QLineEdit *find_edit = nullptr;
    QComboBox *find_mode = nullptr;
    QLabel *status = nullptr;
    HexView *view = nullptr;
};
