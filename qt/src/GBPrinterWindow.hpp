#pragma once
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <vector>

#include "common/video/gb_printout.hpp"

class EmuApplication;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;

/* Emulation > Game Boy Printer, as on win32: a printer on player 1's link port
 * while the window is open, its controls on the left and the paper coming out
 * on the right. Prints can be copied, printed, or saved as PNG or PDF, the
 * whole paper or (its right-click menu) one print, and each finished print can
 * go straight to a file or a printer. */
class GBPrinterWindow : public QWidget
{
  public:
    GBPrinterWindow(QWidget *parent, EmuApplication *app);
    ~GBPrinterWindow() override;

  protected:
    void closeEvent(QCloseEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

  private:
    class PaperView;
    friend class PaperView;
    using Strip = gbprintout::Strip;

    int  zoom() const;
    int  ink() const;
    void setZoom(int zoom);
    void setInk(int ink);
    void tick();
    void refresh(bool force);
    void keepPlace();
    void onEmuThread(const std::function<void()> &func);
    void notice(const QString &text);
    void faultButton();
    void setFault(int fault);
    void fillSendTo();
    void send(const Strip &strip);
    void copy(const Strip &strip);
    void save(const Strip &strip, bool as_pdf);
    void print(const Strip &strip);
    void tearOff();
    void contextMenu(int row, const QPoint &at);
    bool savePicture(const QString &path, const Strip &strip, bool as_pdf);

    EmuApplication *app;
    gbprintout::Paper paper;
    int  mark_from = 0, mark_to = 0;   // the rows a right-click menu is about, outlined
    bool was_printing = false;
    QString last_notice;               // how the last sent print went, until the next one
    QTimer timer;
    std::vector<QPointer<QThread>> jobs;

    PaperView *view;
    QLabel *status_label;
    QLabel *info_label;
    QProgressBar *progress;
    QPushButton *hurry_button, *fault_button, *tear_button, *copy_button, *print_button, *png_button, *pdf_button;
    QComboBox *zoom_combo, *ink_combo, *send_combo;
};
