// Check the installed OneStepBack style through Qt's normal factory and painter.
#include <QApplication>
#include <QImage>
#include <QPainter>
#include <QStyleOptionToolButton>
#include <QToolBar>
#include <cstdio>

int main(int argc, char **argv)
{
  QApplication app(argc, argv);
  QToolBar bar;
  auto *style=bar.style();
  if (style->objectName().compare("OneStepBack",Qt::CaseInsensitive)!=0) return 1;
  if (style->standardPalette().color(QPalette::Window)!=QColor(168,168,168) ||
      style->styleHint(QStyle::SH_EtchDisabledText) || style->styleHint(QStyle::SH_DitherDisabledText)) return 2;
  QStyleOptionToolButton option;
  option.initFrom(&bar);
  option.rect=QRect(0,0,60,28);
  for (auto state : {QStyle::State_Enabled, QStyle::State_On, QStyle::State_MouseOver, QStyle::State_Sunken}) {
    option.state=QStyle::State_Enabled|state;
    QImage image(option.rect.size(),QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::magenta);
    QPainter painter(&image);
    style->drawPrimitive(QStyle::PE_PanelButtonTool,&option,&painter,&bar);
    painter.end();
    QColor expected=state==QStyle::State_On || state==QStyle::State_Sunken ?
          QColor(120,120,120) : QColor(168,168,168);
    if (image.pixelColor(option.rect.center())!=expected) return 3;
    if (state==QStyle::State_MouseOver && image.pixelColor(0,12)==expected) return 4;
  }
  std::printf("Qt %s loaded OneStepBack and painted normal, hovered, pressed and checked toolbar buttons.\n",qVersion());
  return 0;
}
