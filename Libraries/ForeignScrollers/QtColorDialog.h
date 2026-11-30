/* Use the GNUstep color panel through Qt's native dialog interface.
 * GPL-2.0-or-later. */
#pragma once

#include "../NativeUI/NativeUI.h"
#include <QEventLoop>
#include <QGuiApplication>
#include <QPointer>
#include <QTimer>
#include <QWindow>
#include <private/qgenericunixservices_p.h>
#include <private/qguiapplication_p.h>
#include <qpa/qplatformdialoghelper.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformwindow_p.h>

QT_BEGIN_NAMESPACE

class NextSpaceColorDialog final : public QPlatformColorDialogHelper {
  QEventLoop loop;
  QTimer poll;
  NXSColorDialog *panel = nullptr;
  QMetaObject::Connection parentDestroyed;
  QMetaObject::Connection activation;
  QColor color = Qt::white;

  NXSColorModel model() const
  {
    const auto rgb = color.toRgb();
    return {sizeof(NXSColorModel), rgb.redF(), rgb.greenF(), rgb.blueF(), rgb.alphaF()};
  }

  void updateColor(const QColor &next)
  {
    if (next == color) return;
    color = next;
    Q_EMIT currentColorChanged(color);
  }

  void dispatch()
  {
    const QPointer<NextSpaceColorDialog> self(this);
    nxs_native_ui_dispatch_events(0);
    if (!self || !panel) return;
    NXSColorModel value{sizeof(value), -1, 0, 0, 0};
    const int decision = nxs_color_dialog_result(panel, &value);
    const auto *presented = panel;
    if (decision != NXS_COLOR_CANCELLED && value.red >= 0)
      updateColor(QColor::fromRgbF(value.red, value.green, value.blue, value.alpha));
    if (!self || panel != presented || decision == NXS_COLOR_PENDING) return;
    hide();
    if (decision == NXS_COLOR_ACCEPTED) Q_EMIT accept();
    else Q_EMIT reject();
  }

  void activateFrom(QWindow *owner, uint serial)
  {
#if QT_CONFIG(wayland)
    if (!serial || !owner->isExposed()) return;
    auto *window = owner->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!window) return;
    activation = connect(window, &QNativeInterface::Private::QWaylandWindow::xdgActivationTokenCreated,
                         this, [this](const QString &token) {
      if (panel && !token.isEmpty()) nxs_color_dialog_activate(panel, token.toUtf8().constData());
    }, Qt::SingleShotConnection);
    window->requestXdgActivationToken(serial);
#endif
  }

public:
  NextSpaceColorDialog()
  {
    connect(&poll, &QTimer::timeout, this, [this] { dispatch(); });
  }

  ~NextSpaceColorDialog() override { hide(); }

  static bool enabled()
  {
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland")) &&
        qgetenv("NEXTSPACE_NATIVE_CONTROLS") != "off" &&
        qgetenv("NEXTSPACE_TOOLKIT_UI") != "off";
  }

  bool show(Qt::WindowFlags, Qt::WindowModality modality, QWindow *parent) override
  {
    if (panel) return true;
    if (!options() || options()->testOption(QColorDialogOptions::NoButtons) ||
        options()->testOption(QColorDialogOptions::NoEyeDropperButton)) return false;
    if (!parent && modality != Qt::NonModal) parent = QGuiApplication::focusWindow();
    if (!parent || !parent->isVisible() || !parent->handle() ||
        parent->type() == Qt::Popup || parent->type() == Qt::ToolTip) return false;

    uint serial = 0;
#if QT_CONFIG(wayland)
    if (auto *wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
      serial = wayland->lastInputSerial();
#endif
    auto *services = dynamic_cast<QGenericUnixServices *>(
        QGuiApplicationPrivate::platformIntegration()->services());
    const QPointer<QWindow> owner(parent);
    const auto identifier = services ? services->portalWindowIdentifier(parent) : QString();
    const QLatin1String prefix("wayland:");
    if (!owner || !identifier.startsWith(prefix) || identifier.size() == prefix.size()) return false;
    const auto handle = identifier.mid(prefix.size()).toUtf8();
    const auto title = options()->windowTitle().toUtf8();
    const auto initial = model();
    panel = nxs_color_dialog_open(&initial, options()->testOption(QColorDialogOptions::ShowAlphaChannel),
                                  title.constData(), handle.constData());
    if (!panel) return false;
    parentDestroyed = connect(owner, &QObject::destroyed, this, [this] {
      hide();
      Q_EMIT reject();
    });
    activateFrom(owner, serial);
    poll.start(16);
    return true;
  }

  void hide() override
  {
    poll.stop();
    disconnect(parentDestroyed);
    disconnect(activation);
    if (panel) {
      nxs_color_dialog_destroy(panel);
      panel = nullptr;
    }
    if (loop.isRunning()) loop.quit();
  }

  void exec() override
  {
    if (panel && !loop.isRunning()) loop.exec(QEventLoop::DialogExec);
  }

  void setCurrentColor(const QColor &next) override
  {
    if (!next.isValid() || color == next) return;
    color = next;
    if (!panel) return;
    const auto value = model();
    if (nxs_color_dialog_sync(panel, &value)) Q_EMIT currentColorChanged(color);
  }

  QColor currentColor() const override { return color; }
};

QT_END_NAMESPACE
