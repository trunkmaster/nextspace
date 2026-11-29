/* Preserve the original QAction and its shortcut context. GPL-2.0-or-later. */
#include "TerminalShortcuts.h"
#include "QtKeys.h"
#include <QAccessible>
#include <QAction>
#include <QActionEvent>
#include <QCoreApplication>
#include <QIcon>
#include <QKeyEvent>
#include <QTimer>
#include <QVariant>
#include <QWidget>

class NativeShortcuts {
  static bool enabled()
  {
    const QByteArray policy = qgetenv("NEXTSPACE_SHORTCUTS");
    return policy.isEmpty() || policy == "native";
  }

  static Qt::KeyboardModifier command()
  {
    switch (nxs_physical_modifier(NXS_MENU_COMMAND)) {
      case NXS_ALT: return Qt::AltModifier;
      case NXS_CONTROL: return Qt::ControlModifier;
      case NXS_SUPER: return Qt::MetaModifier;
      default: return Qt::NoModifier;
    }
  }

  static QKeySequence equivalent(const QKeySequence &original, Qt::KeyboardModifier modifier)
  {
    const auto [key, mods] = qtKeyStroke(original);
    if (mods == Qt::ControlModifier || mods == (Qt::ControlModifier | Qt::ShiftModifier))
      return QKeySequence((modifier | (mods & Qt::ShiftModifier)) | key);
    return original;
  }

  static unsigned terminalModifiers(Qt::KeyboardModifiers modifiers)
  {
    switch (static_cast<int>(modifiers)) {
      case Qt::ControlModifier: return NXS_CONTROL;
      case Qt::AltModifier: return NXS_ALT;
      case Qt::MetaModifier: return NXS_SUPER;
      default: return 0;
    }
  }

  static QAction *terminalSelectAllAction(QWidget *widget)
  {
    for (QWidget *owner = widget; owner; owner = owner->isWindow() ? nullptr : owner->parentWidget()) {
      for (QAction *action : owner->actions()) {
        const QString name = action->objectName();
        if (action->isVisible() && (name == QStringLiteral("edit_select_all") ||
            name == QStringLiteral("select-all") || action->icon().name() == QStringLiteral("edit-select-all")) &&
            (action->shortcutContext() != Qt::WidgetShortcut || owner == widget))
          return action;
      }
    }
    return nullptr;
  }

  static bool terminalShortcut(QWidget *widget, QKeyEvent *key)
  {
    const unsigned modifiers = terminalModifiers(key->modifiers());
    const char *input = terminal_navigation_for_key(qtLogicalKey(key->key()), modifiers);
    TerminalShortcut shortcut = key->key() == Qt::Key_A ? terminal_a_shortcut(modifiers) : TerminalShortcutNone;
    if (!input && shortcut == TerminalShortcutNone)
      return false;
    QAccessibleInterface *terminal = QAccessible::queryAccessibleInterface(widget);
    if (!terminal || terminal->role() != QAccessible::Terminal)
      return false;
    if (input) {
      key->accept();
      if (key->type() == QEvent::KeyPress) {
        // Deliver the terminal input through the widget's ordinary key path.
        // An unbound key with text keeps window shortcuts out of that path.
        QKeyEvent translated(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier,
                             QString::fromLatin1(input), key->isAutoRepeat());
        QCoreApplication::sendEvent(widget, &translated);
      }
      return true;
    }
    if (shortcut == TerminalSendControlA) {
      // Prevent QAction from claiming the chord. The original key press then
      // reaches the terminal widget through Qt's normal delivery.
      if (key->type() != QEvent::ShortcutOverride)
        return false;
      key->accept();
      return true;
    }

    QAction *action = terminalSelectAllAction(widget);
    if (action && action->property("nextspaceOriginalShortcut").toBool())
      return false;
    QAccessibleTextInterface *text = action ? nullptr : terminal->textInterface();
    if (!action && !text)
      return false;
    key->accept();
    if (key->type() == QEvent::KeyPress) {
      if (action && action->isEnabled() && (!key->isAutoRepeat() || action->autoRepeat()))
        action->trigger();
      else if (text) {
        const int end = text->characterCount();
        if (end > 0 && text->selectionCount() > 0)
          text->setSelection(0, 0, end);
        else if (end > 0)
          text->addSelection(0, end);
      }
    }
    return true;
  }

  static void bind(QAction *action)
  {
    const auto current = action->shortcuts();
    const auto previous = action->property("_nextspaceShortcutAliases").value<QList<QKeySequence>>();
    const auto installed = action->property("_nextspaceInstalledShortcuts").value<QList<QKeySequence>>();
    // Strip aliases only while the action still has the exact list we installed.
    const auto originals = current == installed ? current.mid(previous.size()) : current;
    const auto modifier = command();
    QList<QKeySequence> aliases;
    if (modifier != Qt::NoModifier && !action->property("nextspaceOriginalShortcut").toBool()) {
      for (const auto &original : originals) {
        if (original.count() != 1)
          continue;
        const QKeySequence alias = equivalent(original, modifier);
        if (!originals.contains(alias) && !aliases.contains(alias))
          aliases.append(alias);
      }
    }
    const auto updated = aliases + originals;
    if (updated == current && aliases == previous)
      return;
    action->setProperty("_nextspaceShortcutAliases", QVariant::fromValue(aliases));
    action->setProperty("_nextspaceInstalledShortcuts", QVariant::fromValue(updated));
    if (updated != current)
      action->setShortcuts(updated);
  }

public:
  bool filter(QWidget *widget, QEvent *event)
  {
    if (!enabled()) return false;
    if (event->type() == QEvent::ActionAdded || event->type() == QEvent::ActionChanged) {
      QAction *action = static_cast<QActionEvent *>(event)->action();
      if (!action->property("_nextspaceShortcutPending").toBool()) {
        action->setProperty("_nextspaceShortcutPending", true);
        QTimer::singleShot(0, action, [action] {
          bind(action);
          action->setProperty("_nextspaceShortcutPending", false);
        });
      }
    }
    if ((event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) ||
        !widget->hasFocus())
      return false;
    auto *key = static_cast<QKeyEvent *>(event);
    if (terminalShortcut(widget, key))
      return true;
    const auto modifier = command();
    const auto mods = key->modifiers() & ~Qt::ShiftModifier;
    if (modifier == Qt::NoModifier || modifier == Qt::ControlModifier || mods != modifier)
      return false;

    const QKeySequence shortcut(key->modifiers() | static_cast<Qt::Key>(key->key()));
    // Check the actual focused widget's action scope before Qt can interpret
    // an Alt-based Command chord as a menu mnemonic.
    for (QWidget *owner = widget; owner; owner = owner->isWindow() ? nullptr : owner->parentWidget()) {
      QAction *match = nullptr;
      for (QAction *action : owner->actions()) {
        if (!action->isVisible() || !action->shortcuts().contains(shortcut) ||
            (action->shortcutContext() == Qt::WidgetShortcut && owner != widget))
          continue;
        if (match || action->property("nextspaceOriginalShortcut").toBool() ||
            !action->property("_nextspaceShortcutAliases").value<QList<QKeySequence>>().contains(shortcut))
          return false;
        match = action;
      }
      if (!match)
        continue;
      key->accept();
      if (event->type() == QEvent::KeyPress && match->isEnabled() &&
          (!key->isAutoRepeat() || match->autoRepeat()))
        match->trigger();
      return true;
    }
    return false;
  }
};
