/* Present ordinary Qt popup actions in the shared GNUstep menu.
 * GPL-2.0-or-later. */
#pragma once

#include "QtMenuTransport.h"
#include "QtKeys.h"
extern "C" {
#include "../NativeUI/Bridge/WaylandGeometry.h"
}
#include <QApplication>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QHash>
#include <QMenu>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QSocketNotifier>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>
#include <QWindow>
#include <qpa/qplatformnativeinterface.h>
#include <memory>
#include <vector>

class NativeContextMenus : public QObject {
  struct Entry {
    QPointer<QMenu> menu;
    QPointer<QAction> action;
    QByteArray title;
    QByteArray key;
    QPersistentModelIndex choice;
    unsigned modifiers = 0;
    unsigned flags = 0;
  };
  struct Presentation {
    QPointer<QWidget> sourceWidget;
    QPointer<QMenu> menu;
    QPointer<QComboBox> combo;
    QPointer<QWindow> window;
    QPointer<QAbstractButton> opener;
    QMetaObject::Connection sourceHide;
    std::vector<Entry> entries;
    QList<QPointer<QMenu>> branches;
    QPointer<QMenu> selectedMenu;
    QPointer<QAction> selected;
    QPersistentModelIndex selectedChoice;
    QPoint point;
    uint64_t id = 0;
    uintptr_t source = 0;
    uint32_t serial = 0;
    NXSGeometrySurface *surface = nullptr;
    NativeContextMenus *owner = nullptr;
    bool released = false;
    bool activationReady = false;
    bool opened = false;
    bool closing = false;
    bool sourceClosed = false;

    ~Presentation()
    {
      QObject::disconnect(sourceHide);
      nxs_wayland_activation_cancel(surface, this);
    }
  };

  NXSGeometryDisplay *geometry = nullptr;
  QHash<QWindow *, NXSGeometrySurface *> surfaces;
  QPointer<QWidget> context;
  QPointer<QAbstractButton> pressedButton;
  QPoint contextPoint;
  unsigned generation = 0;
  uint64_t nextPopup = 0;
  QSocketNotifier *notifier = nullptr;
  std::unique_ptr<Presentation> presentation;

  static QByteArray title(const QString &text)
  {
    QString result;
    for (qsizetype i = 0; i < text.size() && text.at(i) != QLatin1Char('\t'); ++i) {
      if (text.at(i) == QLatin1Char('&') &&
          (i + 1 == text.size() || text.at(++i) == QLatin1Char('\t')))
        break;
      result += text.at(i);
    }
    return result.toUtf8();
  }

  static void shortcut(Entry &entry)
  {
    auto sequence = entry.action->shortcut();
    if (sequence.isEmpty()) {
      // Qt's standard editor menus put the platform shortcut after a tab.
      const auto label = entry.action->text();
      const auto tab = label.indexOf(QLatin1Char('\t'));
      if (tab >= 0) sequence = QKeySequence::fromString(label.mid(tab + 1), QKeySequence::NativeText);
    }
    if (sequence.count() != 1) return;
    const auto [key, modifiers] = qtKeyStroke(sequence);
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
      entry.key = QString(QChar(0xf704 + key - Qt::Key_F1)).toUtf8();
    else if (key >= Qt::Key_Space && key <= Qt::Key_AsciiTilde)
      entry.key = QString(QChar(ushort(key))).toLower().toUtf8();
    else
      return;
    const auto command = nxs_physical_modifier(NXS_MENU_COMMAND);
    if (modifiers.testFlag(Qt::ControlModifier) ||
        (command == NXS_SUPER && modifiers.testFlag(Qt::MetaModifier)))
      entry.modifiers |= NXS_MENU_COMMAND;
    if (modifiers.testFlag(Qt::ShiftModifier)) entry.modifiers |= NXS_MENU_SHIFT;
    if (modifiers.testFlag(Qt::AltModifier))
      entry.modifiers |= command == NXS_ALT ? NXS_MENU_COMMAND : NXS_MENU_ALTERNATE;
  }

  static int command(void *opaque, uint64_t id, unsigned phase)
  {
    auto &popup = *static_cast<Presentation *>(opaque);
    if (!popup.sourceWidget || !id || id > popup.entries.size()) return 0;
    const auto &entry = popup.entries[id - 1];
    if (auto combo = popup.combo) {
      const auto &choice = entry.choice;
      if (!currentChoice(combo, choice) || choice.data().toString().toUtf8() != entry.title) return 0;
      if (phase == NXS_COMMAND_EXECUTE) popup.selectedChoice = choice;
      return 1;
    }
    if (!popup.menu) return 0;
    auto action = entry.action;
    if (!action || !action->isEnabled() || !action->isVisible() ||
        !entry.menu || !entry.menu->isEnabled() || !entry.menu->actions().contains(action))
      return 0;
    if (phase == NXS_COMMAND_EXECUTE) {
      popup.selected = action;
      popup.selectedMenu = entry.menu;
    }
    return 1;
  }

  struct WidgetAction : QWidgetAction {
    static bool embedsWidget(const QWidgetAction &action, const QMenu *menu)
    {
      if (auto *widget = action.defaultWidget(); widget && widget->parentWidget() == menu)
        return true;
      // Qt requests a separate widget for each container. Inspect the
      // existing widgets without asking the application to create another.
      const auto widgets = &WidgetAction::createdWidgets;
      for (const auto *widget : (action.*widgets)()) {
        if (widget->parentWidget() == menu) return true;
      }
      return false;
    }
  };

  static bool supported(QMenu *menu, QList<QMenu *> &ancestors)
  {
    if (ancestors.contains(menu) || menu->isTearOffEnabled() ||
        menu->property("nextspaceOriginalControl").toBool()) return false;
    ancestors.append(menu);
    for (auto *action : menu->actions()) {
      if (!action->isVisible()) continue;
      if (auto *widget = qobject_cast<QWidgetAction *>(action); widget &&
          WidgetAction::embedsWidget(*widget, menu)) return false;
      if (auto *branch = action->menu()) {
        if (!supported(branch, ancestors)) return false;
      }
    }
    ancestors.removeLast();
    return true;
  }

  static bool selectable(const QModelIndex &index)
  {
    return index.isValid() && index.flags().testFlag(Qt::ItemIsEnabled) &&
        index.flags().testFlag(Qt::ItemIsSelectable);
  }

  static bool currentChoice(const QComboBox *combo, const QModelIndex &choice)
  {
    return combo->isEnabled() && choice.model() == combo->model() &&
        choice.parent() == combo->rootModelIndex() && choice.column() == combo->modelColumn() &&
        selectable(choice);
  }

  static bool writeItems(Presentation &popup, size_t first, uint64_t branch)
  {
    std::vector<NXSMenuItem> model;
    for (size_t index = first; index < popup.entries.size(); ++index) {
      const auto &entry = popup.entries[index];
      const uint64_t id = entry.flags & NXS_MENU_SEPARATOR ? 0 : index + 1;
      model.push_back({sizeof(NXSMenuItem), -1, id, entry.title.constData(),
                       entry.key.constData(), entry.modifiers, entry.flags});
    }
    const auto application = QGuiApplication::applicationDisplayName().toUtf8();
    return !model.empty() && nxs_qt_menu_items(
        popup.id, branch, application.constData(), model.data(), model.size());
  }

  static bool setItems(Presentation &popup, QMenu *menu, uint64_t branch)
  {
    const auto first = popup.entries.size();
    const bool collapseSeparators = menu->separatorsCollapsible();
    bool separatorPending = false;
    for (auto *action : menu->actions()) {
      if (!action->isVisible()) continue;
      if (collapseSeparators && action->isSeparator()) {
        // A separator only appears between two visible groups. Qt normally
        // drops the leading, trailing and consecutive rows when painting.
        separatorPending = popup.entries.size() > first;
        continue;
      }
      if (separatorPending) {
        Entry separator;
        separator.flags = NXS_MENU_SEPARATOR;
        popup.entries.push_back(std::move(separator));
        separatorPending = false;
      }
      Entry entry;
      entry.menu = menu;
      entry.action = action;
      if (action->isSeparator()) {
        entry.flags = NXS_MENU_SEPARATOR;
      } else {
        entry.title = title(action->text());
        if (!action->isEnabled()) entry.flags |= NXS_MENU_DISABLED;
        if (action->isChecked()) entry.flags |= NXS_MENU_CHECKED;
        if (auto *sub = action->menu()) {
          entry.flags |= NXS_MENU_SUBMENU;
          if (!sub->isEnabled()) entry.flags |= NXS_MENU_DISABLED;
        } else {
          shortcut(entry);
        }
      }
      popup.entries.push_back(std::move(entry));
    }
    return writeItems(popup, first, branch);
  }

  static bool setChoices(Presentation &popup, QComboBox *combo)
  {
    if (combo->count() == 0 || combo->count() > 4096) return false;
    for (int row = 0; row < combo->count(); ++row) {
      const auto item = combo->model()->index(row, combo->modelColumn(), combo->rootModelIndex());
      Entry entry;
      if (item.data(Qt::AccessibleDescriptionRole).toString() == QLatin1String("separator")) {
        entry.flags = NXS_MENU_SEPARATOR;
      } else {
        // Leave styled rows and custom delegates in the toolkit's own view.
        if (item.data(Qt::DecorationRole).isValid() || item.data(Qt::FontRole).isValid() ||
            item.data(Qt::ForegroundRole).isValid() || item.data(Qt::BackgroundRole).isValid() ||
            item.data(Qt::CheckStateRole).isValid()) return false;
        entry.choice = item;
        entry.title = item.data().toString().toUtf8();
        if (entry.title.isEmpty()) return false;
        if (!selectable(item)) entry.flags = NXS_MENU_DISABLED;
      }
      popup.entries.push_back(std::move(entry));
    }
    return writeItems(popup, 0, 0);
  }

  static int lifecycle(void *opaque, uint64_t id, unsigned phase)
  {
    if (phase != NXS_MENU_WILL_OPEN) return 1;
    auto &popup = *static_cast<Presentation *>(opaque);
    if (!id || id > popup.entries.size()) return 0;
    const auto &entry = popup.entries[id - 1];
    auto parent = entry.menu;
    auto action = entry.action;
    if (!parent || !action || !action->isVisible() || !action->isEnabled() ||
        !parent->isVisible() || !parent->actions().contains(action)) return 0;
    QPointer<QMenu> branch = action->menu();
    if (!branch || !branch->isEnabled()) return 0;

    // Open the Qt branch offscreen so aboutToShow can populate it and Qt
    // retains the popup chain for triggered signals and QMenu::exec().
    if (!branch->testAttribute(Qt::WA_DontShowOnScreen)) {
      branch->setAttribute(Qt::WA_DontShowOnScreen);
      popup.branches.append(branch);
    }
    parent->setActiveAction(action);
    if (parent && branch && !branch->isVisible()) {
      const int key = parent->isRightToLeft() ? Qt::Key_Left : Qt::Key_Right;
      QKeyEvent open(QEvent::KeyPress, key, Qt::NoModifier);
      QCoreApplication::sendEvent(parent, &open);
    }
    QList<QMenu *> ancestors;
    return branch && branch->isVisible() && supported(branch, ancestors) &&
        setItems(popup, branch, id);
  }

  static int receive(void *opaque, uint64_t control, uint64_t id, unsigned phase)
  {
    auto *self = static_cast<NativeContextMenus *>(opaque);
    if (!self->presentation || self->presentation->id != control || self->presentation->closing)
      return 0;
    auto &popup = *self->presentation;
    if (id) return phase >= 2 ? lifecycle(&popup, id, phase - 2) : command(&popup, id, phase);
    if (phase != NXS_COMMAND_EXECUTE) return 0;
    popup.closing = true;
    QTimer::singleShot(0, self, [self, control] {
      if (self->presentation && self->presentation->id == control) self->finish();
    });
    return 1;
  }

  bool connectHost()
  {
    const int fd = nxs_qt_menu_connect(receive, this);
    if (fd < 0) return false;
    if (!notifier) {
      notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
      connect(notifier, &QSocketNotifier::activated, this, [this, fd] {
        if (nxs_qt_menu_dispatch(fd)) return;
        notifier->setEnabled(false);
        notifier->deleteLater();
        notifier = nullptr;
        if (presentation) finish();
      });
    }
    return true;
  }

  void observe(QWindow *window)
  {
    // Qt creates wl_surface before assigning its xdg role. An exposed
    // toplevel has already received its compositor configure.
    if (!window->isTopLevel() || !window->isExposed() ||
        (window->type() != Qt::Window && window->type() != Qt::Dialog) ||
        !window->handle() || surfaces.contains(window)) return;
    auto *platform = QGuiApplication::platformNativeInterface();
    if (!platform) return;
    if (!geometry) {
      auto *display = static_cast<wl_display *>(platform->nativeResourceForIntegration("display"));
      geometry = nxs_wayland_geometry_connect(display, display);
      if (!geometry) return;
    }
    auto *surface = static_cast<wl_surface *>(platform->nativeResourceForWindow("surface", window));
    if (surface) {
      auto *observer = nxs_wayland_geometry_observe(geometry, surface, nullptr, nullptr);
      if (observer) surfaces.insert(window, observer);
    }
  }

  void finish()
  {
    auto finished = std::move(presentation);
    auto menu = finished->menu;
    auto source = finished->sourceWidget;
    nxs_wayland_activation_cancel(finished->surface, finished.get());
    finished->surface = nullptr;
    nxs_qt_menu_close(finished->id, true);
    if (auto combo = finished->combo) {
      if (source && source->isVisible() && currentChoice(combo, finished->selectedChoice)) {
        auto view = QPointer<QAbstractItemView>(combo->view());
        view->setCurrentIndex(finished->selectedChoice);
        // The original view commits the selection and emits Qt's activation
        // signals, including when the user chooses the already selected row.
        QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        if (view) QCoreApplication::sendEvent(view, &activate);
      }
      if (combo) combo->hidePopup();
      if (source) source->setAttribute(Qt::WA_DontShowOnScreen, false);
      return;
    }
    auto target = finished->selectedMenu;
    auto selected = finished->selected;
    if (target && target->isVisible() && selected && target->actions().contains(selected)) {
      target->setActiveAction(selected);
      QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      if (target) QCoreApplication::sendEvent(target, &activate);
    }
    if (menu) menu->hide();
    if (menu && !finished->sourceClosed) {
      // The offscreen window can already be marked hidden by Qt's window
      // handling. Still finish the QMenu lifecycle awaited by its opener.
      QHideEvent hidden;
      QCoreApplication::sendEvent(menu, &hidden);
    }
    if (finished->opener && finished->opener->isDown()) finished->opener->setDown(false);
    if (auto *button = qobject_cast<QToolButton *>(finished->opener.data())) {
      QPointer<QMenu> attached = button->menu();
      QPointer<QAction> primary = button->defaultAction();
      const auto actions = button->actions();
      // With a single attached menu, returning through the public no-menu
      // path clears any popup state left after the offscreen exec returns.
      if (attached && (!primary || actions.contains(primary)) &&
          actions.size() == 1 + (primary != nullptr) && actions.contains(attached->menuAction())) {
        QPointer<QToolButton> opener = button;
        const auto popupMode = button->popupMode();
        button->setMenu(nullptr);
        if (opener && primary) {
          opener->setDefaultAction(nullptr);
          if (opener && primary) opener->removeAction(primary);
        }
        if (opener && opener->actions().isEmpty()) opener->showMenu();
        if (opener && attached && !opener->menu()) opener->setMenu(attached);
        if (opener && primary && !opener->defaultAction()) opener->setDefaultAction(primary);
        if (opener) opener->setPopupMode(popupMode);
      }
    }
    for (const auto &branch : finished->branches) {
      if (branch) branch->hide();
      if (branch) branch->setAttribute(Qt::WA_DontShowOnScreen, false);
    }
    if (menu) menu->setAttribute(Qt::WA_DontShowOnScreen, false);
  }

  void openWhenReady(uint64_t id)
  {
    if (!presentation || presentation->id != id || presentation->closing ||
        presentation->opened || !presentation->released || !presentation->activationReady)
      return;
    auto &popup = *presentation;
    if (!popup.sourceWidget || !popup.sourceWidget->isVisible() || !popup.window) {
      finish();
      return;
    }
    if (auto combo = popup.combo) {
      const NXSRect anchor{double(popup.point.x()), double(popup.point.y()),
                           double(combo->width()), double(combo->height())};
      popup.opened = nxs_qt_menu_choice(id, anchor, combo->currentIndex());
    } else {
      popup.opened = nxs_qt_menu_popup(id, popup.point.x(), popup.point.y());
    }
    if (!popup.opened) finish();
  }

  void queueOpen(uint64_t id)
  {
    QTimer::singleShot(0, this, [this, id] { openWhenReady(id); });
  }

  void present(QWidget *sourceWidget)
  {
    if (presentation || sourceWidget->windowType() != Qt::Popup ||
        sourceWidget->testAttribute(Qt::WA_DontShowOnScreen)) return;
    auto *menu = qobject_cast<QMenu *>(sourceWidget);
    auto *combo = qobject_cast<QComboBox *>(sourceWidget->parentWidget());
    if (menu) {
      QList<QMenu *> ancestors;
      if (!supported(menu, ancestors)) return;
      combo = nullptr;
    } else if (combo) {
      if (combo->isEditable() || !combo->property("nextspaceNativeChoice").toBool() ||
          combo->property("nextspaceOriginalControl").toBool() ||
          combo->testAttribute(Qt::WA_StyleSheetTarget)) return;
      auto *view = combo->view();
      const auto *delegate = view->itemDelegate();
      if (view->window() != sourceWidget || !view->inherits("QComboBoxListView") || !delegate ||
          (!delegate->inherits("QComboBoxDelegate") && !delegate->inherits("QComboMenuDelegate"))) return;
    } else {
      return;
    }
    auto *owner = sourceWidget->parentWidget() ? sourceWidget->parentWidget()->window()
        : (context ? context->window() : QApplication::activeWindow());
    if (!owner || owner == sourceWidget) return;
    QWindow *window = owner->windowHandle();
    auto *surface = surfaces.value(window);
    NXSWaylandSurfaceGeometry bounds{};
    if (!nxs_wayland_geometry_read(surface, &bounds) || !bounds.mapped) return;

    auto popup = std::make_unique<Presentation>();
    popup->owner = this;
    popup->surface = surface;
    popup->sourceWidget = sourceWidget;
    popup->menu = menu;
    popup->combo = combo;
    popup->window = window;
    if (pressedButton && pressedButton->window() == owner) popup->opener = pressedButton;
    const QPoint anchor = combo ? combo->mapTo(owner, QPoint())
        : context && context->window() == owner ? context->mapTo(owner, contextPoint)
        : owner->mapFromGlobal(sourceWidget->pos());
    popup->point = QPoint(bounds.x, bounds.y) + anchor;
    if (!connectHost()) return;
    popup->id = (1ull << 41) | ++nextPopup;
    if (!(combo ? setChoices(*popup, combo) : setItems(*popup, menu, 0))) return;
    sourceWidget->setAttribute(Qt::WA_DontShowOnScreen);
    popup->released = QApplication::mouseButtons() == Qt::NoButton;
    if (menu) {
      popup->sourceHide = connect(menu, &QMenu::aboutToHide, this, [source = popup.get()] {
        source->sourceClosed = true;
      });
    }
    presentation = std::move(popup);
    auto &pending = *presentation;
    if (auto *platform = QGuiApplication::platformNativeInterface()) {
      pending.source = quintptr(platform->nativeResourceForWindow("surface", window));
      pending.serial = uint32_t(quintptr(platform->nativeResourceForIntegration("serial")));
      const bool requested = nxs_wayland_activation_request(surface, nullptr, pending.serial, [](void *data, const char *token) {
        auto &popup = *static_cast<Presentation *>(data);
        const char *parent = nxs_wayland_geometry_parent(popup.surface);
        if (token && *token)
          nxs_qt_menu_activation(popup.source, popup.serial, token, parent);
        popup.activationReady = true;
        popup.owner->queueOpen(popup.id);
      }, &pending);
      if (!requested) pending.activationReady = true;
    }
    // An opening press is still owned by Qt. Showing NSMenu before its
    // release can deliver that release to a menu that the user hasn't entered.
    const auto id = pending.id;
    queueOpen(id);
    QTimer::singleShot(250, this, [this, id] {
      if (!presentation || presentation->id != id || presentation->opened) return;
      presentation->activationReady = true;
      if (QApplication::mouseButtons() == Qt::NoButton) presentation->released = true;
      openWhenReady(id);
    });
    context.clear();
  }

public:
  ~NativeContextMenus() override
  {
    if (presentation) presentation->surface = nullptr;
    nxs_wayland_geometry_disconnect(geometry, 0);
  }

  bool filter(QObject *object, QEvent *event)
  {
    static const bool enabled = QApplication::platformName().startsWith(QLatin1String("wayland")) &&
        qgetenv("NEXTSPACE_NATIVE_CONTEXT_MENUS") != "off";
    if (!enabled) return false;
    if (!presentation && event->type() == QEvent::MouseButtonPress) {
      if (auto *widget = qobject_cast<QWidget *>(object)) {
        pressedButton = qobject_cast<QAbstractButton *>(widget);
        if (pressedButton) {
          const auto button = pressedButton;
          QTimer::singleShot(0, this, [this, button] {
            if (pressedButton == button) pressedButton.clear();
          });
        }
      }
    }
    if (auto *window = qobject_cast<QWindow *>(object)) {
      // Wayland dismisses its popup role as the native menu takes input.
      // Keep the offscreen Qt model alive until the native result arrives.
      if (event->type() == QEvent::Close && presentation &&
          presentation->sourceWidget && window == presentation->sourceWidget->windowHandle()) {
        event->ignore();
        return true;
      }
      if (event->type() == QEvent::Expose) observe(window);
      if (event->type() == QEvent::PlatformSurface) {
        auto *surface = static_cast<QPlatformSurfaceEvent *>(event);
        if (surface->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
          auto *observer = surfaces.take(window);
          if (observer && presentation && presentation->surface == observer) {
            presentation->surface = nullptr;
            presentation->window.clear();
            nxs_qt_menu_close(presentation->id, false);
          }
          if (observer) nxs_wayland_geometry_unobserve(observer);
        }
      }
    }
    if (event->type() == QEvent::ContextMenu && !presentation) {
      if (auto *widget = qobject_cast<QWidget *>(object)) {
        auto *request = static_cast<QContextMenuEvent *>(event);
        context = widget;
        contextPoint = widget->rect().contains(request->pos()) ? request->pos() : widget->rect().center();
        const auto current = ++generation;
        QTimer::singleShot(0, this, [this, current] { if (current == generation) context.clear(); });
      }
    } else if (event->type() == QEvent::Show && !presentation) {
      if (auto *widget = qobject_cast<QWidget *>(object)) present(widget);
    } else if (presentation && !presentation->closing) {
      auto *widget = qobject_cast<QWidget *>(object);
      const bool source = object == presentation->window || (widget &&
          (widget->window() == presentation->sourceWidget || widget->window()->windowHandle() == presentation->window));
      if (event->type() == QEvent::Hide && object == presentation->sourceWidget) {
        if (presentation->opened) nxs_qt_menu_close(presentation->id, false);
        else {
          presentation->closing = true;
          QTimer::singleShot(0, this, [this] { finish(); });
        }
      }
      if (event->type() == QEvent::MouseButtonRelease && !presentation->released &&
          static_cast<QMouseEvent *>(event)->buttons() == Qt::NoButton) {
        presentation->released = true;
        queueOpen(presentation->id);
        // Qt still has its internal popup grab. Its hidden menu must not
        // interpret the opening release as a click outside the projection.
        return true;
      }
      if (presentation->opened && source && event->type() == QEvent::MouseButtonPress) {
        // The press dismisses the native popup. Replaying it to Qt can
        // rebuild the source menu before its aboutToHide runs.
        nxs_qt_menu_source_press(presentation->source);
        return true;
      }
      if (presentation->opened && source && event->type() == QEvent::KeyPress && event->spontaneous()) {
        auto *key = static_cast<QKeyEvent *>(event);
        const QByteArray text = key->text().toUtf8();
        NXSKeyEvent input{sizeof(input), NXS_KEY_DOWN, 0, qtLogicalKey(key->key()),
                         unsigned(key->isAutoRepeat()), text.constData(), nullptr};
        if (key->modifiers().testFlag(Qt::AltModifier)) input.modifiers |= NXS_ALT;
        if (key->modifiers().testFlag(Qt::ControlModifier)) input.modifiers |= NXS_CONTROL;
        if (key->modifiers().testFlag(Qt::ShiftModifier)) input.modifiers |= NXS_SHIFT;
        if (key->modifiers().testFlag(Qt::MetaModifier)) input.modifiers |= NXS_SUPER;
        if (input.key == NXS_KEY_ESCAPE) nxs_qt_menu_close(presentation->id, false);
        else nxs_qt_menu_key(presentation->id, &input);
        return true;
      }
    }
    return false;
  }
};
