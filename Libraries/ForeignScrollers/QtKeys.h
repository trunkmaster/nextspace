/* Shared Qt 5 and Qt 6 key sequence access. GPL-2.0-or-later. */
#pragma once

#include "../NativeUI/NativeUI.h"
#include <QKeySequence>
#include <utility>

inline std::pair<Qt::Key, Qt::KeyboardModifiers> qtKeyStroke(const QKeySequence &sequence)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  const auto stroke = sequence[0];
  return {stroke.key(), stroke.keyboardModifiers()};
#else
  const int stroke = sequence[0];
  return {static_cast<Qt::Key>(stroke & ~Qt::KeyboardModifierMask),
          static_cast<Qt::KeyboardModifier>(stroke & Qt::KeyboardModifierMask)};
#endif
}

inline unsigned qtLogicalKey(int key)
{
  switch (key) {
    case Qt::Key_Left: return NXS_KEY_LEFT;
    case Qt::Key_Right: return NXS_KEY_RIGHT;
    case Qt::Key_Up: return NXS_KEY_UP_ARROW;
    case Qt::Key_Down: return NXS_KEY_DOWN_ARROW;
    case Qt::Key_Home: return NXS_KEY_HOME;
    case Qt::Key_End: return NXS_KEY_END;
    case Qt::Key_PageUp: return NXS_KEY_PAGE_UP;
    case Qt::Key_PageDown: return NXS_KEY_PAGE_DOWN;
    case Qt::Key_Insert: return NXS_KEY_INSERT;
    case Qt::Key_Backspace: return NXS_KEY_BACKSPACE;
    case Qt::Key_Delete: return NXS_KEY_DELETE;
    case Qt::Key_Escape: return NXS_KEY_ESCAPE;
    case Qt::Key_Return: case Qt::Key_Enter: return NXS_KEY_ENTER;
    case Qt::Key_Tab: case Qt::Key_Backtab: return NXS_KEY_TAB;
    default: return key >= Qt::Key_F1 && key <= Qt::Key_F24 ? NXS_KEY_F1 + key - Qt::Key_F1 : NXS_KEY_TEXT;
  }
}
