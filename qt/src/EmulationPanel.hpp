#pragma once
#include "ui_EmulationPanel.h"
#include <QTimer>

class EmuApplication;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSlider;

class EmulationPanel :
    public Ui::EmulationPanel,
    public QWidget
{
  public:
    explicit EmulationPanel(EmuApplication *app);
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

    EmuApplication *app;

  private:
    // Fast-forward caps, as win32's Emulator Settings sliders.
    QSlider *ff_speed_slider = nullptr;
    QSlider *ff_speed_gb_slider = nullptr;
    QLabel *ff_speed_label = nullptr;
    QLabel *ff_speed_gb_label = nullptr;
    void showFFSpeed(QSlider *slider, QLabel *label);

    // Game Boy tilt: the mode, the listed mode's sensitivity, and a live test.
    QComboBox *tilt_mode_combo = nullptr;
    QSlider *tilt_sensitivity_slider = nullptr;
    QLabel *tilt_sensitivity_label = nullptr;
    QLineEdit *tilt_test_edit = nullptr;
    QLabel *tilt_test_hint = nullptr;
    QTimer tilt_test_timer;
    unsigned tilt_test_keys = 0; // tilt keys held while the test box has focus
    void showTiltMode();
    void updateTiltTest();

    // Toggle backdrop's cycle: Game's Own pinned first, the rest ticked and ordered.
    QListWidget *backdrop_list = nullptr;
    bool backdrop_filling = false;
    void fillBackdropList(int select);
    void storeBackdropList();
    void moveBackdropRow(int from, int to);
};
