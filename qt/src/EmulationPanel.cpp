#include "EmulationPanel.hpp"
#include "EmuApplication.hpp"
#include "EmuBinding.hpp"
#include "EmuConfig.hpp"
#include "SDLInputManager.hpp"
#include "Snes9xController.hpp"
#include "snes9x.h"
#include "gfx.h"
#include "sgb/sgb.h"

#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QVBoxLayout>
#include <cstdlib>
#include <cstring>

// Fast-forward caps in percent of normal speed; 0 (the last stop) = unlimited.
static const int kFFSpeedStops[] = { 150, 200, 250, 300, 400, 500, 600, 800, 1000, 0 };
static const int kFFSpeedStopCount = (int)(sizeof(kFFSpeedStops) / sizeof(kFFSpeedStops[0]));

static int ffSpeedToStop(int speed)
{
    int best = kFFSpeedStopCount - 1;
    for (int i = 0; i < kFFSpeedStopCount; i++)
        if (std::abs(kFFSpeedStops[i] - speed) < std::abs(kFFSpeedStops[best] - speed))
            best = i;
    return best;
}

static const char *const kTiltModes[3] = {
    QT_TRANSLATE_NOOP("EmulationPanel", "Keys only"),
    QT_TRANSLATE_NOOP("EmulationPanel", "Analog stick"),
    QT_TRANSLATE_NOOP("EmulationPanel", "Motion controls"),
};

static const char *const kBackdropNames[S9X_BACKDROP_STEPS] = {
    QT_TRANSLATE_NOOP("EmulationPanel", "Game's Own"),
    QT_TRANSLATE_NOOP("EmulationPanel", "Magenta"),
    QT_TRANSLATE_NOOP("EmulationPanel", "Green"),
    QT_TRANSLATE_NOOP("EmulationPanel", "Cyan"),
    QT_TRANSLATE_NOOP("EmulationPanel", "Checkerboard"),
};

// A Backdrop step's chip: Game's Own is "none" (white, red slash), the checker
// the transparency grid in the two greys the PPU draws it with.
static QIcon backdropSwatch(int step)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::black);
    QPainter p(&pixmap);
    const QRect r(1, 1, 14, 14);
    if (step == 0)
    {
        p.fillRect(r, Qt::white);
        p.setPen(QPen(QColor(230, 0, 0), 2));
        p.drawLine(r.left() + 1, r.bottom() - 1, r.right() - 1, r.top() + 1);
    }
    else if (step == S9X_BACKDROP_STEPS - 1)
    {
        const int cell = 4;
        for (int y = 0; y < r.height(); y += cell)
            for (int x = 0; x < r.width(); x += cell)
                p.fillRect(QRect(r.left() + x, r.top() + y, cell, cell).intersected(r),
                           ((x / cell + y / cell) & 1) ? QColor(198, 198, 198) : QColor(Qt::white));
    }
    else
    {
        // The RGB565 colours S9xSetBackdropStep forces: magenta, green, cyan.
        static const QColor colours[3] = { QColor(255, 0, 255), QColor(0, 255, 0), QColor(0, 255, 255) };
        p.fillRect(r, colours[(step - 1) % 3]);
    }
    return QIcon(pixmap);
}

EmulationPanel::EmulationPanel(EmuApplication *app_)
    : app(app_)
{
    setupUi(this);

    auto connect_checkbox = [&](QCheckBox *box, bool *config) {
        connect(box, &QCheckBox::clicked, [&, box, config](bool is_checked) {
            *config = is_checked;
            app->updateSettings();
        });
    };
    auto connect_spin = [&](QSpinBox *box, int *config) {
        connect(box, &QSpinBox::valueChanged, [&, box, config](int value) {
            *config = value;
            app->updateSettings();
        });
    };
    auto connect_combo = [&](QComboBox *box, int *config) {
        connect(box, &QComboBox::activated, [&, box, config](int index) {
            *config = index;
            app->updateSettings();
        });
    };
    connect_combo(comboBox_speed_control_method, &app->config->speed_sync_method);
    connect(doubleSpinBox_frame_rate, &QDoubleSpinBox::valueChanged, [&](double value) {
        app->config->fixed_frame_rate = value;
    });

    connect_spin(spinBox_rewind_buffer_size, &app->config->rewind_buffer_size);
    connect_spin(spinBox_rewind_frames, &app->config->rewind_frame_interval);
    connect_spin(spinBox_run_ahead_frames, &app->config->run_ahead_frames);
    connect_spin(spinBox_fast_forward_skip_frames, &app->config->fast_forward_skip_frames);
    connect_checkbox(checkBox_avi_hires, &app->config->avi_hires);

    connect_checkbox(checkBox_allow_invalid_vram_access, &app->config->allow_invalid_vram_access);
    connect_checkbox(checkBox_allow_opposing_dpad_directions, &app->config->allow_opposing_dpad_directions);
    connect_combo(comboBox_overclock, &app->config->overclock);
    connect_spin(spinBox_overclock_scanlines, &app->config->overclock_scanlines);
    connect_checkbox(checkBox_remove_sprite_limit, &app->config->remove_sprite_limit);
    connect_checkbox(checkBox_use_shadow_echo_buffer, &app->config->enable_shadow_buffer);
    connect_spin(spinBox_superfx_clock_speed, &app->config->superfx_clock_multiplier);
    connect_combo(comboBox_sound_filter, &app->config->sound_filter);

    // Fast-forward speed sliders, one for SNES games and one for Game Boy games.
    auto ff_grid = new QGridLayout;
    auto add_ff_row = [&](int row, const QString &text, QSlider *&slider, QLabel *&label, int *config) {
        ff_grid->addWidget(new QLabel(text), row, 0);
        slider = new QSlider(Qt::Horizontal);
        slider->setRange(0, kFFSpeedStopCount - 1);
        slider->setPageStep(1);
        slider->setTickPosition(QSlider::TicksBelow);
        slider->setTickInterval(1);
        slider->setMinimumWidth(200);
        ff_grid->addWidget(slider, row, 1);
        label = new QLabel;
        label->setMinimumWidth(70);
        ff_grid->addWidget(label, row, 2);
        QSlider *s = slider;
        QLabel *l = label;
        connect(slider, &QSlider::valueChanged, this, [this, s, l, config](int stop) {
            showFFSpeed(s, l);
            if (*config != kFFSpeedStops[stop])
            {
                *config = kFFSpeedStops[stop];
                app->updateSettings();
            }
        });
    };
    add_ff_row(0, tr("Fast-forward (SNES):"), ff_speed_slider, ff_speed_label, &app->config->fast_forward_speed);
    add_ff_row(1, tr("Fast-forward (Game Boy):"), ff_speed_gb_slider, ff_speed_gb_label, &app->config->fast_forward_speed_gb);
    ff_grid->setColumnStretch(3, 1);
    verticalLayout_2->addLayout(ff_grid);

    // Game Boy tilt (Kirby Tilt 'n' Tumble, Command Master).
    auto tilt_group = new QGroupBox(QStringLiteral("Game Boy Tilt"));
    auto tilt_grid = new QGridLayout(tilt_group);
    tilt_grid->addWidget(new QLabel(tr("Tilt mode (GBC):")), 0, 0);
    tilt_mode_combo = new QComboBox;
    for (const char *mode : kTiltModes)
        tilt_mode_combo->addItem(tr(mode));
    tilt_grid->addWidget(tilt_mode_combo, 0, 1);
    connect(tilt_mode_combo, &QComboBox::activated, this, [this](int mode) {
        app->config->gb_tilt_source = mode;
        showTiltMode();
    });

    tilt_grid->addWidget(new QLabel(tr("Tilt sensitivity (GBC):")), 1, 0);
    tilt_sensitivity_slider = new QSlider(Qt::Horizontal);
    tilt_sensitivity_slider->setRange(2, 40); // 10-200% in 5% steps
    tilt_sensitivity_slider->setPageStep(2);
    tilt_sensitivity_slider->setTickPosition(QSlider::TicksBelow);
    tilt_sensitivity_slider->setTickInterval(2);
    tilt_sensitivity_slider->setMinimumWidth(200);
    tilt_grid->addWidget(tilt_sensitivity_slider, 1, 1);
    tilt_sensitivity_label = new QLabel;
    tilt_sensitivity_label->setMinimumWidth(50);
    tilt_grid->addWidget(tilt_sensitivity_label, 1, 2);
    connect(tilt_sensitivity_slider, &QSlider::valueChanged, this, [this](int value) {
        app->config->gbTiltSensitivityOf(app->config->gb_tilt_source) = value * 5;
        tilt_sensitivity_label->setText(QString("%1%").arg(value * 5));
    });

    tilt_grid->addWidget(new QLabel(tr("Tilt test (GBC):")), 2, 0);
    tilt_test_edit = new QLineEdit;
    tilt_test_edit->setReadOnly(true);
    tilt_test_edit->setMinimumWidth(260);
    tilt_test_edit->installEventFilter(this);
    tilt_grid->addWidget(tilt_test_edit, 2, 1);
    tilt_test_hint = new QLabel;
    tilt_test_hint->setWordWrap(true);
    tilt_grid->addWidget(tilt_test_hint, 2, 2, 1, 2);
    tilt_grid->setColumnStretch(3, 1);
    verticalLayout->insertWidget(1, tilt_group);

    tilt_test_timer.setInterval(50);
    connect(&tilt_test_timer, &QTimer::timeout, this, [this] { updateTiltTest(); });

    // Toggle backdrop's cycle, as win32's list: ticked colors in the order the shortcut steps.
    auto backdrop_group = new QGroupBox(tr("Toggle backdrop:"));
    auto backdrop_row = new QHBoxLayout(backdrop_group);
    backdrop_list = new QListWidget;
    backdrop_list->setDragDropMode(QAbstractItemView::InternalMove);
    backdrop_list->setDefaultDropAction(Qt::MoveAction);
    backdrop_list->setSelectionMode(QAbstractItemView::SingleSelection);
    backdrop_list->setMaximumHeight(120);
    backdrop_list->setMaximumWidth(200);
    backdrop_row->addWidget(backdrop_list);
    auto buttons = new QVBoxLayout;
    auto up = new QPushButton(tr("Up"));
    auto down = new QPushButton(tr("Down"));
    auto reset = new QPushButton(tr("Reset"));
    buttons->addWidget(up);
    buttons->addWidget(down);
    buttons->addWidget(reset);
    buttons->addStretch(1);
    backdrop_row->addLayout(buttons);
    auto note = new QLabel(tr("The hotkey steps through the ticked colors in this order. Drag or use Up/Down to reorder."));
    note->setWordWrap(true);
    backdrop_row->addWidget(note, 1);
    verticalLayout->insertWidget(verticalLayout->count() - 1, backdrop_group);

    connect(up, &QPushButton::clicked, this, [this] {
        const int row = backdrop_list->currentRow();
        moveBackdropRow(row, row - 1);
    });
    connect(down, &QPushButton::clicked, this, [this] {
        const int row = backdrop_list->currentRow();
        moveBackdropRow(row, row + 1);
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        app->config->backdrop_cycle = "1,2,3,4";
        app->updateSettings();
        fillBackdropList(backdrop_list->currentRow());
    });
    connect(backdrop_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *) {
        if (!backdrop_filling)
            storeBackdropList();
    });
    // A drag: Game's Own goes back to the top if it moved, then the order is kept.
    connect(backdrop_list->model(), &QAbstractItemModel::rowsMoved, this, [this] {
        if (!backdrop_filling)
            QTimer::singleShot(0, this, [this] { storeBackdropList(); });
    });

    // The panel outgrew the window: its contents scroll.
    auto content = new QWidget;
    auto content_layout = new QVBoxLayout(content);
    content_layout->setContentsMargins(verticalLayout->contentsMargins());
    while (verticalLayout->count())
    {
        QLayoutItem *item = verticalLayout->takeAt(0);
        if (item->widget())
        {
            content_layout->addWidget(item->widget());
            delete item;
        }
        else if (item->layout())
            content_layout->addLayout(item->layout());
        else
            content_layout->addItem(item);
    }
    auto area = new QScrollArea;
    area->setWidget(content);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    verticalLayout->setContentsMargins(0, 0, 0, 0);
    verticalLayout->addWidget(area);
}

void EmulationPanel::showFFSpeed(QSlider *slider, QLabel *label)
{
    const int speed = kFFSpeedStops[slider->value()];
    if (!speed)
        label->setText(tr("Unlimited"));
    else if (speed % 100)
        label->setText(QString("%1.%2x").arg(speed / 100).arg(speed % 100 / 10));
    else
        label->setText(QString("%1x").arg(speed / 100));
}

// The slider edits the listed mode's sensitivity; the list is also the mode in use.
void EmulationPanel::showTiltMode()
{
    const int mode = app->config->gb_tilt_source;
    tilt_mode_combo->setCurrentIndex(mode);
    const int sens = app->config->gbTiltSensitivityOf(mode);
    tilt_sensitivity_slider->setValue(sens / 5);
    tilt_sensitivity_label->setText(QString("%1%").arg(tilt_sensitivity_slider->value() * 5));
    updateTiltTest();
}

// The tilt the listed mode holds the console at right now, at its sensitivity,
// in g and as the word the cart's sensor reads.
void EmulationPanel::updateTiltTest()
{
    const int mode = app->config->gb_tilt_source;
    float ax = 0.0f, ay = 0.0f;
    int source = S9X_GB_TILT_SRC_KEYS;
    QString hint = tr("Click the box, then hold tilt keys.");
    if (mode == 1)
    {
        if (app->input_manager->getTiltStick(&ax, &ay))
        {
            source = S9X_GB_TILT_SRC_STICK;
            hint = tr("Push the left stick.");
        }
        else
            hint = tr("No gamepad found.");
    }
    else if (mode == 2)
    {
        if (app->input_manager->getTiltMotion(&ax, &ay))
        {
            source = S9X_GB_TILT_SRC_MOTION;
            hint = tr("Tilt the controller.");
        }
        else
            hint = tr("No motion sensor found.");
    }

    const unsigned keys = tilt_test_keys | app->tilt_keys_down;
    float x, y;
    S9xSGBTiltTarget(keys, app->config->gb_tilt_sensitivity, source, ax, ay,
                     app->config->gbTiltSensitivityOf(mode), &x, &y);
    char text[96];
    snprintf(text, sizeof(text), "X %+.2f g (%04X)   Y %+.2f g (%04X)",
             x, S9xSGBTiltSensorWord(x), y, S9xSGBTiltSensorWord(y));
    // only on a change, so the boxes don't flicker
    if (tilt_test_edit->text() != text)
        tilt_test_edit->setText(text);
    if (tilt_test_hint->text() != hint)
        tilt_test_hint->setText(hint);
}

// The test box takes the keyboard: a tilt shortcut's key held there tilts the readout.
bool EmulationPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == tilt_test_edit && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease))
    {
        auto key_event = static_cast<QKeyEvent *>(event);
        if (key_event->isAutoRepeat())
            return true;
        const bool pressed = event->type() == QEvent::KeyPress;
        static const char *const directions[4] = { "GBTiltLeft", "GBTiltRight", "GBTiltUp", "GBTiltDown" };
        const auto mods = key_event->modifiers();
        auto pressed_binding = EmuBinding::keyboard(key_event->key(), mods.testFlag(Qt::ShiftModifier),
                                                    mods.testFlag(Qt::AltModifier), mods.testFlag(Qt::ControlModifier),
                                                    mods.testFlag(Qt::MetaModifier));
        bool handled = false;
        for (int i = 0; i < EmuConfig::num_shortcuts; i++)
            for (int t = 0; t < 4; t++)
            {
                if (strcmp(EmuConfig::getShortcutNames()[i], directions[t]) != 0)
                    continue;
                for (int b = 0; b < EmuConfig::allowed_bindings; b++)
                {
                    auto &binding = app->config->binding.shortcuts[i * EmuConfig::allowed_bindings + b];
                    if (binding.type != EmuBinding::Keyboard)
                        continue;
                    // A release matches on the key alone: its modifiers may be up already.
                    if (pressed ? binding == pressed_binding : binding.keycode == key_event->key())
                    {
                        if (pressed)
                            tilt_test_keys |= 1u << t;
                        else
                            tilt_test_keys &= ~(1u << t);
                        handled = true;
                    }
                }
            }
        if (handled)
        {
            updateTiltTest();
            return true;
        }
    }
    else if (watched == tilt_test_edit && event->type() == QEvent::FocusOut)
        tilt_test_keys = 0;
    return QWidget::eventFilter(watched, event);
}

void EmulationPanel::fillBackdropList(int select)
{
    S9xBackdropCycle cycle;
    S9xParseBackdropCycle(app->config->backdrop_cycle.c_str(), cycle);
    backdrop_filling = true;
    backdrop_list->clear();
    for (int i = 0; i < S9X_BACKDROP_STEPS; i++)
    {
        auto item = new QListWidgetItem(backdropSwatch(cycle.step[i]), tr(kBackdropNames[cycle.step[i]]));
        item->setData(Qt::UserRole, cycle.step[i]);
        if (i == 0)
        {
            // Game's Own: always on, never moved.
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            item->setCheckState(Qt::Checked);
        }
        else
        {
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
            item->setCheckState(cycle.on[i] ? Qt::Checked : Qt::Unchecked);
        }
        backdrop_list->addItem(item);
    }
    if (select >= 0 && select < S9X_BACKDROP_STEPS)
        backdrop_list->setCurrentRow(select);
    backdrop_filling = false;
}

// The list's order and ticks, into the config and the core.
void EmulationPanel::storeBackdropList()
{
    S9xBackdropCycle cycle = S9xDefaultBackdropCycle();
    int n = 1;
    for (int row = 0; row < backdrop_list->count() && n < S9X_BACKDROP_STEPS; row++)
    {
        auto item = backdrop_list->item(row);
        const int step = item->data(Qt::UserRole).toInt();
        if (step == 0)
            continue;
        cycle.step[n] = step;
        cycle.on[n] = item->checkState() == Qt::Checked;
        n++;
    }
    char text[32];
    S9xFormatBackdropCycle(cycle, text, sizeof(text));
    app->config->backdrop_cycle = text;
    app->updateSettings();

    // Dropped above Game's Own: it goes back to the top, the dropped row selected.
    if (backdrop_list->count() && backdrop_list->item(0)->data(Qt::UserRole).toInt() != 0)
    {
        auto current = backdrop_list->currentItem();
        const int step = current ? current->data(Qt::UserRole).toInt() : -1;
        int select = -1;
        for (int i = 0; i < S9X_BACKDROP_STEPS; i++)
            if (cycle.step[i] == step)
                select = i;
        fillBackdropList(select);
    }
}

// Row 0 (Game's Own) never moves.
void EmulationPanel::moveBackdropRow(int from, int to)
{
    if (from < 1 || from >= S9X_BACKDROP_STEPS || to < 1 || to >= S9X_BACKDROP_STEPS || to == from)
        return;
    backdrop_filling = true;
    auto item = backdrop_list->takeItem(from);
    backdrop_list->insertItem(to, item);
    backdrop_list->setCurrentRow(to);
    backdrop_filling = false;
    storeBackdropList();
}

void EmulationPanel::showEvent(QShowEvent *event)
{
    auto &config = app->config;
    comboBox_speed_control_method->setCurrentIndex(config->speed_sync_method);
    doubleSpinBox_frame_rate->setValue(config->fixed_frame_rate);
    spinBox_fast_forward_skip_frames->setValue(config->fast_forward_skip_frames);
    ff_speed_slider->setValue(ffSpeedToStop(config->fast_forward_speed));
    ff_speed_gb_slider->setValue(ffSpeedToStop(config->fast_forward_speed_gb));
    showFFSpeed(ff_speed_slider, ff_speed_label);
    showFFSpeed(ff_speed_gb_slider, ff_speed_gb_label);

    spinBox_rewind_buffer_size->setValue(config->rewind_buffer_size);
    spinBox_rewind_frames->setValue(config->rewind_frame_interval);
    spinBox_run_ahead_frames->setValue(config->run_ahead_frames);
    checkBox_avi_hires->setChecked(config->avi_hires);

    // A game on the allow-invalid-VRAM list overrides the preference for
    // itself; show that and disable the box so the automatic choice is visible
    // and cannot be written back over the preference. The handler is on
    // clicked(), so setting the state here raises no signal.
    {
        // core->active (not Settings.StopEmulation, which the Qt frontend
        // never clears) is this frontend's "a ROM is running" flag.
        const bool vram_auto = app->core->active &&
            Settings.BlockInvalidVRAMAccessOverride;
        checkBox_allow_invalid_vram_access->setChecked(
            vram_auto ? !Settings.BlockInvalidVRAMAccess : config->allow_invalid_vram_access);
        checkBox_allow_invalid_vram_access->setEnabled(!vram_auto);
    }
    checkBox_allow_opposing_dpad_directions->setChecked(config->allow_opposing_dpad_directions);
    comboBox_overclock->setCurrentIndex(config->overclock);
    spinBox_overclock_scanlines->setValue(config->overclock_scanlines);
    checkBox_remove_sprite_limit->setChecked(config->remove_sprite_limit);
    checkBox_use_shadow_echo_buffer->setChecked(config->enable_shadow_buffer);
    spinBox_superfx_clock_speed->setValue(config->superfx_clock_multiplier);
    comboBox_sound_filter->setCurrentIndex(config->sound_filter);

    showTiltMode();
    tilt_test_keys = 0;
    tilt_test_timer.start();
    fillBackdropList(backdrop_list->currentRow());

    QWidget::showEvent(event);
}

void EmulationPanel::hideEvent(QHideEvent *event)
{
    tilt_test_timer.stop();
    tilt_test_keys = 0;
    QWidget::hideEvent(event);
}
