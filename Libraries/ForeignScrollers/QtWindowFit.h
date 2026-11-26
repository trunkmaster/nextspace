/* Fit oversized Qt window content to the NEXTSPACE work area.
 * GPL-2.0-or-later. */
#include "../../Protocols/nextspace-geometry.h"
#include "nextspace-application-v1-client-protocol.h"
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QHash>
#include <QLayout>
#include <QMainWindow>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QSocketNotifier>
#include <QTimer>
#include <QVBoxLayout>

class NativeWindowFit : public QObject {
  struct Viewport {
    QPointer<QScrollArea> scroller;
    QSize explicitMinimum;
  };
  struct DialogViewport : Viewport {
    QPointer<QDialogButtonBox> buttons;
    QPointer<QWidget> placeholder;
    QPointer<QLayout> buttonLayout;
    int buttonSpacing = 0;
  };

  wl_display *display = nullptr;
  wl_registry *registry = nullptr;
  nextspace_application_v1 *application = nullptr;
  uint32_t globalName = 0;
  QHash<QString, QRect> areas;
  QHash<QString, QRect> incoming;
  QHash<QMainWindow *, Viewport> windows;
  QHash<QDialog *, DialogViewport> dialogs;
  bool pending = false;

  static void resetAreas(void *data, nextspace_application_v1 *)
  {
    static_cast<NativeWindowFit *>(data)->incoming.clear();
  }

  static void addArea(void *data, nextspace_application_v1 *, const char *name,
                      int32_t x, int32_t y, int32_t width, int32_t height)
  {
    if (width > 0 && height > 0)
      static_cast<NativeWindowFit *>(data)->incoming.insert(QString::fromUtf8(name), QRect(x, y, width, height));
  }

  static void commitAreas(void *data, nextspace_application_v1 *)
  {
    auto *self = static_cast<NativeWindowFit *>(data);
    self->areas.swap(self->incoming);
    self->queueFit();
  }

  static void addGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface,
                        uint32_t version)
  {
    auto *self = static_cast<NativeWindowFit *>(data);
    if (self->application || version < 6 || qstrcmp(interface, nextspace_application_v1_interface.name))
      return;
    auto *application = static_cast<nextspace_application_v1 *>(
        wl_registry_bind(registry, name, &nextspace_application_v1_interface, 6));
    if (!application) return;
    static const nextspace_application_v1_listener listener = {resetAreas, addArea, commitAreas};
    self->application = application;
    self->globalName = name;
    nextspace_application_v1_add_listener(application, &listener, self);
  }

  static void removeGlobal(void *data, wl_registry *, uint32_t name)
  {
    auto *self = static_cast<NativeWindowFit *>(data);
    if (self->globalName != name) return;
    nextspace_application_v1_destroy(self->application);
    self->application = nullptr;
    self->globalName = 0;
    self->areas.clear();
    self->queueFit();
  }

  QRect workArea(QScreen *screen) const
  {
    if (!screen) return {};
    QRect best = areas.value(screen->name());
    if (best.isValid()) return best;
    qint64 greatest = 0;
    for (auto area : areas) {
      const QRect overlap = area.intersected(screen->geometry());
      const qint64 pixels = qint64(overlap.width()) * overlap.height();
      if (overlap.isValid() && pixels > greatest) {
        greatest = pixels;
        best = area;
      }
    }
    return best;
  }

  static void restoreViewport(QMainWindow *window, Viewport &state)
  {
    QScrollArea *scroller = state.scroller;
    QWidget *body = scroller->takeWidget();
    window->takeCentralWidget();
    window->setCentralWidget(body);
    window->setMinimumSize(state.explicitMinimum);
    state.scroller.clear();
    scroller->deleteLater();
  }

  static void fit(QMainWindow *window, Viewport &state, QRect area)
  {
    if (!window->isVisible() || window->isFullScreen()) return;
    QWidget *central = window->centralWidget();
    if (state.scroller && central != state.scroller)
      state.scroller.clear();  // The application installed a new central widget.
    QWidget *body = state.scroller ? state.scroller->widget() : central;
    if (!body || qobject_cast<QAbstractScrollArea *>(body)) return;

    const QSize frame(2 * NS_FRAME_BORDER_WIDTH, NS_FRAME_TITLE_HEIGHT + NS_FRAME_RESIZE_HEIGHT);
    const QSize available = area.size() - frame;
    const QSize trim = (window->size() - central->size()).expandedTo(QSize(0, 0));
    const QSize bodyMinimum = body->minimumSizeHint().expandedTo(body->minimumSize());
    const QSize required = state.scroller ? (bodyMinimum + trim).expandedTo(state.explicitMinimum) :
        window->minimumSizeHint().expandedTo(window->minimumSize());
    const bool wrap = area.isValid() &&
        (required.width() > available.width() || required.height() > available.height());
    if (wrap == bool(state.scroller)) return;

    QPointer<QWidget> focus = window->focusWidget();
    if (wrap) {
      // A QMainWindow can have an explicit minimum in addition to its layout
      // minimum. Store only the former so future changes still follow Qt.
      const QSize hinted = window->minimumSizeHint();
      const QSize current = window->minimumSize();
      state.explicitMinimum = QSize(current.width() > hinted.width() ? current.width() : 0,
                                   current.height() > hinted.height() ? current.height() : 0);
      auto *scroller = new QScrollArea;
      scroller->setFrameShape(QFrame::NoFrame);
      scroller->setWidgetResizable(true);
      scroller->setWidget(window->takeCentralWidget());
      state.scroller = scroller;
      window->setCentralWidget(scroller);
      window->setMinimumSize(state.explicitMinimum.boundedTo(available.expandedTo(QSize(1, 1))));
      if (!window->isMaximized()) window->resize(window->size().boundedTo(available));
    } else {
      restoreViewport(window, state);
    }
    if (focus && focus->window() == window) focus->setFocus(Qt::OtherFocusReason);
  }

  static void layoutWidgets(QLayout *layout, QList<QWidget *> &widgets)
  {
    if (auto *menu = layout->menuBar()) widgets.append(menu);
    for (int i = 0; i < layout->count(); ++i) {
      auto *item = layout->itemAt(i);
      if (auto *child = item->widget()) widgets.append(child);
      else if (auto *nested = item->layout()) layoutWidgets(nested, widgets);
    }
  }

  static QDialogButtonBox *dialogButtons(QDialog *dialog, int availableWidth)
  {
    QDialogButtonBox *buttons = nullptr;
    for (auto *box : dialog->findChildren<QDialogButtonBox *>()) {
      if (box->window() != dialog || !box->isVisible() || box->orientation() != Qt::Horizontal ||
          box->mapTo(dialog, QPoint()).y() < dialog->height() / 2) continue;
      if (buttons) return nullptr;
      buttons = box;
    }
    return buttons && buttons->minimumSizeHint().width() <= availableWidth ? buttons : nullptr;
  }

  static void pinDialogButtons(QVBoxLayout *viewport, DialogViewport &state, QDialogButtonBox *buttons)
  {
    if (!buttons) return;
    QWidget *parent = buttons->parentWidget();
    QLayout *layout = parent->layout();
    if (!layout) return;

    // Keep the original layout slot, alignment and stretch for live scale changes.
    auto *placeholder = new QWidget(parent);
    placeholder->hide();
    auto *item = layout->replaceWidget(buttons, placeholder);
    if (!item) {
      delete placeholder;
      return;
    }
    delete item;
    state.buttons = buttons;
    state.placeholder = placeholder;
    state.buttonLayout = layout;
    state.buttonSpacing = qMax(0, layout->spacing());
    viewport->setSpacing(state.buttonSpacing);
    viewport->addWidget(buttons);
    buttons->show();
  }

  static void fit(QDialog *dialog, DialogViewport &state, QRect area)
  {
    if (!area.isValid() || !dialog->isVisible() || dialog->isFullScreen() ||
        !dialog->layout() || dialog->property("nextspaceOriginalControl").toBool()) return;

    const QSize frame(2 * NS_FRAME_BORDER_WIDTH, NS_FRAME_TITLE_HEIGHT + NS_FRAME_RESIZE_HEIGHT);
    const QSize available = (area.size() - frame).expandedTo(QSize(1, 1));
    QWidget *body = state.scroller ? state.scroller->widget() : dialog;
    QSize content = body->minimumSizeHint();
    if (state.buttons && !state.buttons->isHidden()) {
      const QSize footer = state.buttons->minimumSizeHint();
      content.setWidth(qMax(content.width(), footer.width()));
      content.rheight() += footer.height() + state.buttonSpacing;
    }
    const QSize minimum = content.expandedTo(
        state.scroller ? state.explicitMinimum : dialog->minimumSize());
    const bool wrap = minimum.width() > available.width() || minimum.height() > available.height();
    QPointer<QWidget> focus = dialog->focusWidget();
    if (wrap && !state.scroller) {
      state.explicitMinimum = dialog->minimumSize();
      QList<QWidget *> managed;
      layoutWidgets(dialog->layout(), managed);
      QList<QWidget *> ordered;
      for (auto *child : dialog->children()) {
        auto *widget = qobject_cast<QWidget *>(child);
        if (widget && managed.contains(widget)) ordered.append(widget);
      }
      if (ordered.isEmpty()) return;
      QDialogButtonBox *buttons = dialogButtons(dialog, available.width());
      auto *scroller = new QScrollArea(dialog);
      // Occupy the content's original child position. A dialog may own
      // models that must outlive the views in its layout during teardown.
      scroller->stackUnder(ordered.first());
      body = new QWidget(dialog);
      body->setLayout(dialog->layout());
      scroller->setFrameShape(QFrame::NoFrame);
      scroller->setWidgetResizable(true);
      scroller->setFocusPolicy(Qt::NoFocus);
      scroller->setWidget(body);
      auto *layout = new QVBoxLayout(dialog);
      layout->setContentsMargins(0, 0, 0, 0);
      layout->addWidget(scroller);
      pinDialogButtons(layout, state, buttons);
      for (auto *widget : ordered)
        if (widget->parentWidget() == body) widget->raise();
      state.scroller = scroller;
      dialog->setMinimumSize(0, 0);
    } else if (!wrap && state.scroller) {
      QScrollArea *scroller = state.scroller;
      if (state.buttons && state.placeholder && state.buttonLayout) {
        const bool visible = !state.buttons->isHidden();
        dialog->layout()->removeWidget(state.buttons);
        delete state.buttonLayout->replaceWidget(state.placeholder, state.buttons);
        delete state.placeholder;
        if (visible) state.buttons->show();
      }
      state.buttons.clear();
      state.placeholder.clear();
      state.buttonLayout.clear();
      const auto children = body->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
      scroller->takeWidget();
      delete dialog->layout();
      dialog->setLayout(body->layout());
      for (auto *widget : children)
        if (widget->parentWidget() == dialog) widget->stackUnder(scroller);
      dialog->setMinimumSize(state.explicitMinimum);
      state.scroller.clear();
      scroller->deleteLater();
      body->deleteLater();
    }
    if (!dialog->isMaximized() && dialog->size() != dialog->size().boundedTo(available))
      dialog->resize(dialog->size().boundedTo(available));
    if (focus && focus->window() == dialog && dialog->focusWidget() != focus)
      focus->setFocus(Qt::OtherFocusReason);
  }

  void queueFit()
  {
    if (pending) return;
    pending = true;
    QTimer::singleShot(0, this, [this] {
      pending = false;
      const auto current = windows.keys();
      for (auto *window : current) {
        auto item = windows.find(window);
        if (item != windows.end()) fit(window, item.value(), workArea(window->screen()));
      }
      const auto currentDialogs = dialogs.keys();
      for (auto *dialog : currentDialogs) {
        auto item = dialogs.find(dialog);
        if (item != dialogs.end()) fit(dialog, item.value(), workArea(dialog->screen()));
      }
    });
  }

public:
  NativeWindowFit()
  {
    if (!QApplication::platformName().startsWith(QLatin1String("wayland")) ||
        qgetenv("NEXTSPACE_NATIVE_CONTROLS") == "off") return;
    // Use a dedicated registry connection so GTK and both Qt versions can
    // consume the same compositor protocol without private Qt headers.
    display = wl_display_connect(nullptr);
    if (!display) return;
    registry = wl_display_get_registry(display);
    if (!registry) {
      wl_display_disconnect(display);
      display = nullptr;
      return;
    }
    static const wl_registry_listener listener = {addGlobal, removeGlobal};
    wl_registry_add_listener(registry, &listener, this);
    wl_display_flush(display);
    auto *input = new QSocketNotifier(wl_display_get_fd(display), QSocketNotifier::Read, this);
    connect(input, &QSocketNotifier::activated, this, [this, input] {
      if (wl_display_dispatch(display) < 0) input->setEnabled(false);
      else wl_display_flush(display);
    });
  }

  ~NativeWindowFit() override
  {
    if (!display) return;
    if (application) nextspace_application_v1_destroy(application);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
  }

  void observe(QWidget *widget, QEvent::Type event)
  {
    if (!display || (event != QEvent::Show && event != QEvent::Resize &&
                     event != QEvent::LayoutRequest && event != QEvent::ScreenChangeInternal)) return;
    if (!widget->isWindow()) return;
    if (auto *window = qobject_cast<QMainWindow *>(widget)) {
      if (!windows.contains(window)) {
        windows.insert(window, Viewport{});
        connect(window, &QObject::destroyed, this, [this, window] { windows.remove(window); });
      }
    } else if (auto *dialog = qobject_cast<QDialog *>(widget)) {
      if (!dialogs.contains(dialog)) {
        dialogs.insert(dialog, DialogViewport{});
        connect(dialog, &QObject::destroyed, this, [this, dialog] { dialogs.remove(dialog); });
      }
    } else {
      return;
    }
    queueFit();
  }
};
