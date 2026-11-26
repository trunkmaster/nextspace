/* GTK-rendered OneStepBack chrome for Qt Widgets. GPL-3.0-or-later. */
#include <QImage>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleOption>
#include <QStylePlugin>
#include <QTabBar>
#include <QtWidgets/qdrawutil.h>

namespace {
enum Face {
  Window, Toolbar, ToolButton, Button, Menu, MenuBar, Header, Entry, Notebook,
  TopTab, BottomTab, LeftTab, RightTab, Swatches
};
enum Swatch { Base, Lighter, Darker, Black, White, Accent, LightEdge };
constexpr int cell = 64; // 16 logical pixels, rendered by GTK at 4x.

class OneStepBackStyle final : public QProxyStyle {
  QPixmap artwork{QStringLiteral(":/nextspace/onestepback/controls.png")};

  static QColor color(Swatch swatch) {
    static const QImage samples(QStringLiteral(":/nextspace/onestepback/controls.png"));
    return samples.pixelColor(swatch*cell + cell/2, Swatches*cell + cell/2);
  }

  void paintFace(Face face, const QStyleOption *option, QPainter *painter) const {
    State state = option->state;
    bool checked = state.testFlag(State_On) || state.testFlag(State_Selected);
    int column = 0;
    if (!state.testFlag(State_Enabled)) column = checked ? 6 : 5;
    else if (state.testFlag(State_Sunken)) column = 2;
    else if (checked) column = state.testFlag(State_MouseOver) ? 4 : 3;
    else if (state.testFlag(State_MouseOver)) column = 1;
    // Keep GTK's edges at their logical width. Only the flat interior stretches.
    int margin = qMin(2, qMin(option->rect.width(), option->rect.height())/2);
    qDrawBorderPixmap(painter, option->rect, QMargins(margin,margin,margin,margin),
        artwork, QRect(column*cell,face*cell,cell,cell), QMargins(8,8,8,8));
  }

public:
  OneStepBackStyle() : QProxyStyle(QStringLiteral("windows")) {}

  static void setThemeColors(QPalette &palette) {
    for (auto role : {QPalette::Window, QPalette::Button, QPalette::AlternateBase, QPalette::ToolTipBase})
      palette.setColor(role,color(Base));
    for (auto role : {QPalette::WindowText,QPalette::ButtonText,QPalette::Text,QPalette::ToolTipText}) {
      palette.setColor(role,color(Black));
      palette.setColor(QPalette::Disabled,role,color(Darker));
    }
    palette.setColor(QPalette::Base,color(Lighter));
    palette.setColor(QPalette::Light,color(LightEdge));
    palette.setColor(QPalette::Midlight,color(Lighter));
    palette.setColor(QPalette::Mid,color(Darker));
    palette.setColor(QPalette::Dark,color(Darker));
    palette.setColor(QPalette::Shadow,color(Black));
    palette.setColor(QPalette::Highlight,color(Darker));
    palette.setColor(QPalette::HighlightedText,color(Lighter));
    palette.setColor(QPalette::BrightText,color(White));
    palette.setColor(QPalette::Link,color(Accent));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    palette.setColor(QPalette::Accent,color(Accent));
#endif
  }

  void polish(QPalette &palette) override {
    QProxyStyle::polish(palette);
    setThemeColors(palette);
  }

  QPalette standardPalette() const override {
    QPalette palette=QProxyStyle::standardPalette();
    setThemeColors(palette);
    return palette;
  }

  int styleHint(StyleHint hint,const QStyleOption *option,const QWidget *widget,
                QStyleHintReturn *result) const override {
    // GTK paints disabled text once, using the theme's darker foreground.
    if (hint==SH_EtchDisabledText || hint==SH_DitherDisabledText) return 0;
    // Qt wraps long menus into columns by default. Keep a scrollable column
    // so the last items remain reachable on smaller Wayland work areas.
    if (hint==SH_Menu_Scrollable) return 1;
    return QProxyStyle::styleHint(hint,option,widget,result);
  }

  void drawControl(ControlElement element,const QStyleOption *option,QPainter *painter,
                   const QWidget *widget) const override {
    switch (element) {
      case CE_ToolBar: paintFace(Toolbar,option,painter); return;
      case CE_HeaderSection: paintFace(Header,option,painter); return;
      case CE_TabBarTabShape: {
        auto tab=qstyleoption_cast<const QStyleOptionTab *>(option);
        if (!tab) break;
        switch (tab->shape) {
          case QTabBar::RoundedWest: case QTabBar::TriangularWest: paintFace(LeftTab,option,painter); return;
          case QTabBar::RoundedEast: case QTabBar::TriangularEast: paintFace(RightTab,option,painter); return;
          case QTabBar::RoundedSouth: case QTabBar::TriangularSouth: paintFace(BottomTab,option,painter); return;
          default: paintFace(TopTab,option,painter); return;
        }
      }
      default: break;
    }
    QProxyStyle::drawControl(element,option,painter,widget);
  }

  void drawPrimitive(PrimitiveElement element,const QStyleOption *option,QPainter *painter,
                     const QWidget *widget) const override {
    switch (element) {
      case PE_PanelToolBar: paintFace(Toolbar,option,painter); return;
      case PE_PanelButtonTool: paintFace(ToolButton,option,painter); return;
      case PE_PanelButtonCommand: paintFace(Button,option,painter); return;
      case PE_PanelMenuBar: paintFace(MenuBar,option,painter); return;
      case PE_PanelMenu: paintFace(Menu,option,painter); return;
      case PE_PanelLineEdit: paintFace(Entry,option,painter); return;
      case PE_FrameTabWidget: paintFace(Notebook,option,painter); return;
      default: QProxyStyle::drawPrimitive(element,option,painter,widget);
    }
  }
};
}

class OneStepBackPlugin final : public QStylePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QStyleFactoryInterface" FILE "style.json")
public:
  QStyle *create(const QString &key) override {
    return key.compare(QStringLiteral("OneStepBack"), Qt::CaseInsensitive)==0 ? new OneStepBackStyle : nullptr;
  }
};
#include "OneStepBackStyle.moc"
