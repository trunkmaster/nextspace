/* Standard QWidget drawing backed by the shared GNUstep provider.
 * Qt remains responsible for input, actions and accessibility. GPL-2.0-or-later. */
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QHash>
#include <QImage>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProxyStyle>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QStyleFactory>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QStyleOptionFrame>
#include <QStyleOptionSpinBox>
#include <QStyleOptionTab>
#include <QStyleOptionViewItem>
#include <QTabBar>
#include <QTextEdit>

static QStyle *copyWidgetStyle(const QWidget *widget)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 1, 0)
  const auto key = widget->style()->name();
#else
  const auto key = widget->style()->objectName();
#endif
  if (auto *base = QStyleFactory::create(key)) return base;
  // Toolkits can wrap the application style in an unnamed proxy. Use the
  // session's configured style for inherited widgets in that case.
  if (key.isEmpty() && !widget->testAttribute(Qt::WA_SetStyle))
    return QStyleFactory::create(qEnvironmentVariable("QT_STYLE_OVERRIDE"));
  return nullptr;
}

/* Use the existing NSTabView artwork while Qt owns the label, active page,
 * tab buttons, reordering and keyboard navigation. */
class NativeTabStyle final : public QProxyStyle {
  // Leave room for the sloped ends of the GNUstep tab artwork.
  static constexpr int contentInset = 6;
  struct Face {
    QImage image;
    qreal left;
    qreal right;
    qreal height;
  };
  NXSControl *control;
  mutable QHash<int, Face> faces;
  mutable QImage strip;
  mutable QColor stripBackground;
  mutable qreal density = 0;

  NativeTabStyle(QStyle *base, NXSControl *control) : QProxyStyle(base), control(control) {}

  static bool supports(const QWidget *widget)
  {
    const auto *bar = qobject_cast<const QTabBar *>(widget);
    return bar && bar->shape() == QTabBar::RoundedNorth && bar->layoutDirection() == Qt::LeftToRight &&
        !bar->property("nextspaceOriginalControl").toBool();
  }

  void updateDensity(qreal scale) const
  {
    if (scale == density) return;
    density = scale;
    faces.clear();
    strip = QImage();
  }

  bool paintStrip(const QRect &rect, QPainter *painter) const
  {
    const qreal scale = painter->device()->devicePixelRatioF();
    updateDensity(scale);
    if (strip.isNull()) renderFace(1, 0, 0, scale);
    if (strip.isNull()) return false;
    painter->fillRect(rect, stripBackground);
    const qreal height = qMin<qreal>(rect.height(), strip.height() / scale);
    painter->drawImage(QRectF(rect.x(), rect.y() + rect.height() - height, rect.width(), height),
                       strip, QRectF(0, strip.height() - height * scale, 1, height * scale));
    return true;
  }

  static QStyleOptionTab insetContent(const QStyleOptionTab &tab)
  {
    QStyleOptionTab content(tab);
    const int inset = qMin(contentInset, qMax(0, (tab.rect.width() - 1) / 2));
    content.rect.adjust(inset, 0, -inset, 0);
    return content;
  }

  Face renderFace(int count, int index, int selected, qreal scale) const
  {
    NXSTabItem items[5]{};
    for (int i = 0; i < count; ++i) {
      items[i].size = sizeof(NXSTabItem);
      items[i].identifier = i + 1;
      items[i].title = "            ";
    }
    NXSControlConfig config{};
    config.size = sizeof(config);
    config.width = 512;
    config.height = 56;
    config.enabled = true;
    if (!nxs_control_sync(control, &config) ||
        !nxs_control_tab_items(control, items, count, selected + 1)) return {};

    const NXSBitmap bitmap = nxs_control_draw(control, scale);
    if (!bitmap.pixels) return {};
    auto rect = [this](int i) { return nxs_control_tab_item_rect(control, i + 1); };
    const NXSRect tab = rect(index);
    const NXSRect previous = index > 0 ? rect(index - 1) : NXSRect{};
    const NXSRect next = index + 1 < count ? rect(index + 1) : NXSRect{};
    // Include each outer cap or the shared junction with the next tab.
    const qreal left = index > 0 ? (previous.x + previous.width + tab.x) / 2 : 0;
    const qreal right = index + 1 < count
        ? (tab.x + tab.width + next.x) / 2 : tab.x + tab.width + rect(0).x;
    const qreal height = tab.y + tab.height;
    const QRect source = QRectF(left * scale, 0, (right - left) * scale, height * scale).toAlignedRect();
    if (tab.width <= 0 || height <= 0 || source.isEmpty() ||
        !QRect(0, 0, bitmap.width, bitmap.height).contains(source)) return {};
    const QImage image(bitmap.pixels, bitmap.width, bitmap.height, bitmap.stride,
                       QImage::Format_ARGB32_Premultiplied);
    if (strip.isNull()) {
      const int blank = bitmap.width - qRound(16 * scale);
      strip = image.copy(blank, 0, 1, source.height());
      stripBackground = image.pixelColor(bitmap.width / 2, qRound(40 * scale));
    }
    return {image.copy(source), tab.x - left + 2, right - tab.x - tab.width + 2, height};
  }

  bool paintTab(const QStyleOptionTab &tab, QPainter *painter) const
  {
    const bool first = tab.position == QStyleOptionTab::Beginning || tab.position == QStyleOptionTab::OnlyOneTab;
    const bool last = tab.position == QStyleOptionTab::End || tab.position == QStyleOptionTab::OnlyOneTab;
    // Allow an inactive tab to have a selected neighbor on either side, or
    // have the selection far enough away for an inactive/inactive junction.
    const int index = first ? 0 : 2;
    const int count = last ? index + 1 : index + 3;
    int selected = tab.state.testFlag(State_Selected) || count == 1 ? index : (first ? count - 1 : 0);
    if (tab.selectedPosition == QStyleOptionTab::PreviousIsSelected && !first) selected = index - 1;
    if (tab.selectedPosition == QStyleOptionTab::NextIsSelected && !last) selected = index + 1;
    const qreal scale = painter->device()->devicePixelRatioF();
    updateDensity(scale);
    const int key = count * 25 + index * 5 + selected;
    auto slot = faces.constFind(key);
    if (slot == faces.constEnd()) slot = faces.insert(key, renderFace(count, index, selected, scale));
    const Face &face = slot.value();
    if (face.image.isNull()) return false;

    const qreal width = tab.rect.width();
    const qreal height = qMin<qreal>(tab.rect.height(), face.height);
    const qreal factor = qMin<qreal>(1, width / (face.left + face.right));
    const qreal left = face.left * factor;
    const qreal right = face.right * factor;
    const QRectF target(tab.rect.x(), tab.rect.y() + tab.rect.height() - height, width, height);
    const qreal imageWidth = face.image.width(), imageHeight = face.image.height();
    // Stretch only the flat center. The bevel and junctions keep their size.
    painter->drawImage(QRectF(target.x(), target.y(), left, height), face.image,
                       QRectF(0, 0, face.left * scale, imageHeight));
    painter->drawImage(QRectF(target.x() + left, target.y(), width - left - right, height), face.image,
                       QRectF(imageWidth / 2, 0, 1, imageHeight));
    painter->drawImage(QRectF(target.right() - right, target.y(), right, height), face.image,
                       QRectF(imageWidth - face.right * scale, 0, face.right * scale, imageHeight));
    return true;
  }

public:
  ~NativeTabStyle() override { nxs_control_destroy(control); }

  static void attach(QTabBar *bar)
  {
    if (bar->property("nextspaceNativeTabs").toBool() ||
        bar->property("nextspaceOriginalControl").toBool() ||
        bar->testAttribute(Qt::WA_StyleSheetTarget) || !bar->styleSheet().isEmpty() ||
        qgetenv("NEXTSPACE_NATIVE_CONTROLS") == "off") return;
    QStyle *base = copyWidgetStyle(bar);
    if (!base) return;
    NXSControl *control = nxs_control_create(NXS_TABVIEW, nullptr, nullptr, nullptr);
    if (!control) {
      delete base;
      return;
    }
    auto *style = new NativeTabStyle(base, control);
    style->setParent(bar);
    bar->setProperty("nextspaceNativeTabs", true);
    bar->setStyle(style);
    bar->setAttribute(Qt::WA_StyledBackground);
  }

  int pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const override
  {
    // Each slice already includes its half of the adjoining native junction.
    if (metric == PM_TabBarTabOverlap && supports(widget)) return 0;
    return QProxyStyle::pixelMetric(metric, option, widget);
  }

  void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                      const QWidget *widget) const override
  {
    if (supports(widget) && option->rect.isValid()) {
      if (element == PE_Widget && paintStrip(option->rect, painter)) return;
      if (element == PE_FrameTabBarBase && paintStrip(option->rect, painter)) return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
  }

  QSize sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &content,
                         const QWidget *widget) const override
  {
    QSize size = QProxyStyle::sizeFromContents(type, option, content, widget);
    if (type == CT_TabBarTab && supports(widget))
      size.rwidth() += 2 * contentInset;
    return size;
  }

  QRect subElementRect(SubElement element, const QStyleOption *option,
                       const QWidget *widget) const override
  {
    const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
    if ((element == SE_TabBarTabLeftButton || element == SE_TabBarTabRightButton) &&
        tab && supports(widget)) {
      const auto content = insetContent(*tab);
      return QProxyStyle::subElementRect(element, &content, widget);
    }
    return QProxyStyle::subElementRect(element, option, widget);
  }

  void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                   const QWidget *widget) const override
  {
    const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
    if (element == CE_TabBarTab && tab && supports(widget) && tab->rect.isValid() && paintTab(*tab, painter)) {
      const auto content = insetContent(*tab);
      QProxyStyle::drawControl(CE_TabBarTabLabel, &content, painter, widget);
      return;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
  }
};

class NativeItemViewStyle final : public QProxyStyle {
  NXSControl *indicator = nullptr;
  const bool nativeRows;

public:
  NativeItemViewStyle(QStyle *base, bool nativeRows)
      : QProxyStyle(base), indicator(nxs_control_create(NXS_CHECKBOX, nullptr, nullptr, nullptr)),
        nativeRows(nativeRows) {}
  ~NativeItemViewStyle() override { nxs_control_destroy(indicator); }

  void drawPrimitive(PrimitiveElement element,const QStyleOption *option,QPainter *painter,
                     const QWidget *widget) const override
  {
    const auto *row=qstyleoption_cast<const QStyleOptionViewItem *>(option);
    if (element == PE_IndicatorItemViewItemCheck && option && indicator &&
        widget && !widget->property("nextspaceOriginalControl").toBool()) {
      NXSControlConfig config{};
      config.size = sizeof(config);
      config.width = option->rect.width();
      config.height = option->rect.height();
      config.enabled = option->state.testFlag(State_Enabled);
      config.state = option->state.testFlag(State_NoChange) ? -1 : option->state.testFlag(State_On);
      if (nxs_control_sync(indicator, &config)) {
        const auto scale = painter->device()->devicePixelRatioF();
        const auto bitmap = nxs_control_draw(indicator, scale);
        if (bitmap.pixels) {
          QImage image(bitmap.pixels, bitmap.width, bitmap.height, bitmap.stride,
                       QImage::Format_ARGB32_Premultiplied);
          image.setDevicePixelRatio(scale);
          painter->drawImage(option->rect.topLeft(), image);
          return;
        }
      }
    }
    if (nativeRows && element==PE_PanelItemViewItem && row) {
      if (row->state & State_Selected)
        painter->fillRect(row->rect,row->palette.highlight());
      else if (row->backgroundBrush.style()!=Qt::NoBrush)
        painter->fillRect(row->rect,row->backgroundBrush);
      else if (row->features & QStyleOptionViewItem::Alternate)
        painter->fillRect(row->rect,row->palette.alternateBase());
      return;
    }
    // A style may fill its entire focus rectangle. Keep the keyboard focus
    // cue on its perimeter so it leaves the native row color visible.
    if (nativeRows && element==PE_FrameFocusRect && option) {
      painter->save();
      painter->setClipRegion(QRegion(option->rect).subtracted(option->rect.adjusted(1,1,-1,-1)),
                             Qt::IntersectClip);
      QProxyStyle::drawPrimitive(element,option,painter,widget);
      painter->restore();
      return;
    }
    QProxyStyle::drawPrimitive(element,option,painter,widget);
  }
};

static void attachNativeItemView(QAbstractItemView *view)
{
  if (view->property("nextspaceNativeItemView").toBool() || view->testAttribute(Qt::WA_SetStyle) ||
      view->property("nextspaceOriginalControl").toBool() ||
      qgetenv("NEXTSPACE_NATIVE_CONTROLS")=="off") return;
  QStyle *base=copyWidgetStyle(view);
  if (!base) return;
  auto *list=qobject_cast<QListView *>(view);
  NXSListAppearance face{};
  face.size=sizeof(face);
  const bool nativeRows=list && list->viewMode()==QListView::ListMode &&
      !list->testAttribute(Qt::WA_SetPalette) && nxs_control_list_appearance(&face);
  if (nativeRows) {
    QPalette palette=list->palette();
    palette.setColor(QPalette::Base,QColor::fromRgb(face.background));
    palette.setColor(QPalette::Text,QColor::fromRgb(face.text));
    palette.setColor(QPalette::Highlight,QColor::fromRgb(face.selection));
    palette.setColor(QPalette::HighlightedText,QColor::fromRgb(face.text));
    palette.setColor(QPalette::Disabled,QPalette::Text,QColor::fromRgb(face.disabled_text));
    palette.setColor(QPalette::Disabled,QPalette::HighlightedText,QColor::fromRgb(face.disabled_text));
    list->setPalette(palette);
  }
  auto *style=new NativeItemViewStyle(base,nativeRows);
  view->setProperty("nextspaceNativeItemView",true);
  style->setParent(view);
  view->setStyle(style);
}

#include "QtLineEdit.h"

/* Use the shared NSSlider face. QSlider retains hit testing, ticks, drag
 * tracking, keyboard bindings, and the application's value model. */
class NativeSliderStyle final : public QProxyStyle {
  NXSControl *control;

  NativeSliderStyle(QStyle *base, NXSControl *control) : QProxyStyle(base), control(control) {}

  bool drawSlider(const QStyleOptionSlider &option, QPainter *painter, const QWidget *widget) const
  {
    const bool vertical = option.orientation == Qt::Vertical;
    const auto knob = nxs_control_slider_minimum(control, vertical);
    if (knob.width <= 0 || knob.height <= 0) return false;
    const auto center = [&](int position) {
      QStyleOptionSlider endpoint(option);
      endpoint.sliderPosition = position;
      const QPointF point = QRectF(subControlRect(CC_Slider, &endpoint, SC_SliderHandle, widget)).center();
      return vertical ? point.y() : point.x();
    };
    const qreal first = center(option.minimum);
    const qreal last = center(option.maximum);
    const qreal start = qMin(first, last);
    const qreal length = qMax(first, last) - start;
    const qreal position = length > 0 ? qBound(0.0, (center(option.sliderPosition) - start) / length, 1.0) : 0.5;
    const QRectF handle = subControlRect(CC_Slider, &option, SC_SliderHandle, widget);
    NXSControlConfig config{};
    config.size = sizeof(config);
    config.width = knob.width + (vertical ? 0 : length);
    config.height = knob.height + (vertical ? length : 0);
    if ((config.height > config.width) != vertical) return false;
    config.enabled = option.state.testFlag(State_Enabled);
    config.maximum = 1;
    config.value = vertical ? 1 - position : position;
    if (!nxs_control_sync(control, &config)) return false;
    nxs_control_focus(control, option.state.testFlag(State_HasFocus));
    const qreal scale = painter->device()->devicePixelRatioF();
    const auto bitmap = nxs_control_draw(control, scale);
    if (!bitmap.pixels) return false;
    QImage image(bitmap.pixels, bitmap.width, bitmap.height, bitmap.stride,
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    const QPointF origin(vertical ? handle.center().x() - knob.width / 2 : start - knob.width / 2,
                         vertical ? start - knob.height / 2 : handle.center().y() - knob.height / 2);
    painter->drawImage(origin, image);
    return true;
  }

public:
  ~NativeSliderStyle() override { nxs_control_destroy(control); }

  static void attach(QSlider *slider)
  {
    if (slider->property("nextspaceNativeControl").toBool() ||
        slider->property("nextspaceOriginalControl").toBool() ||
        slider->testAttribute(Qt::WA_StyleSheetTarget) ||
        qgetenv("NEXTSPACE_NATIVE_CONTROLS") == "off") return;
    QStyle *base = copyWidgetStyle(slider);
    if (!base) return;
    NXSControl *control = nxs_control_create(NXS_SLIDER, nullptr, nullptr, nullptr);
    if (!control) {
      delete base;
      return;
    }
    auto *style = new NativeSliderStyle(base, control);
    style->setParent(slider);
    slider->setProperty("nextspaceNativeControl", true);
    slider->setStyle(style);
  }

  void drawComplexControl(ComplexControl which, const QStyleOptionComplex *option,
                          QPainter *painter, const QWidget *widget) const override
  {
    if (which == CC_Slider) {
      const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
      if (slider && widget && !widget->property("nextspaceOriginalControl").toBool() &&
          !widget->testAttribute(Qt::WA_StyleSheetTarget) &&
          slider->subControls.testFlag(SC_SliderHandle) && slider->subControls.testFlag(SC_SliderGroove) &&
          drawSlider(*slider, painter, widget)) {
        QStyleOptionSlider ticks(*slider);
        ticks.subControls &= SC_SliderTickmarks;
        if (ticks.subControls) QProxyStyle::drawComplexControl(which, &ticks, painter, widget);
        return;
      }
    }
    QProxyStyle::drawComplexControl(which, option, painter, widget);
  }
};

class NativeSpinStyle final : public QProxyStyle {
  NXSControl *stepper;
  NXSSize size;

  NativeSpinStyle(QStyle *base, NXSControl *stepper, NXSSize size)
      : QProxyStyle(base), stepper(stepper), size(size) {}

  bool drawStep(const QStyleOptionSpinBox &spin, SubControl part, QPainter *painter,
                const QWidget *widget) const
  {
    const QRect target = subControlRect(CC_SpinBox, &spin, part, widget);
    if (target.isEmpty()) return false;
    const bool up = part == SC_SpinBoxUp;
    const bool enabled = spin.state.testFlag(State_Enabled) &&
        spin.stepEnabled.testFlag(up ? QAbstractSpinBox::StepUpEnabled : QAbstractSpinBox::StepDownEnabled);
    const bool pressed = enabled && spin.state.testFlag(State_Sunken) && spin.activeSubControls.testFlag(part);
    NXSControlConfig config{};
    config.size = sizeof(config);
    config.width = size.width;
    config.height = size.height;
    config.minimum = 0;
    config.maximum = 2;
    config.value = 1;
    config.enabled = enabled;
    config.state = up ? 1 : -1;
    config.press = pressed ? NXS_PRESS_HELD : NXS_PRESS_RELEASED;
    if (!nxs_control_sync(stepper, &config)) return false;

    const NXSRect bounds = nxs_control_stepper_part(stepper, up ? 1 : -1);
    if (bounds.width <= 0 || bounds.height <= 0) return false;
    const double scale = painter->device()->devicePixelRatioF();
    const NXSBitmap bitmap = nxs_control_draw(stepper, scale);
    if (!bitmap.pixels) return false;
    const QImage image(bitmap.pixels, bitmap.width, bitmap.height, bitmap.stride,
                       QImage::Format_ARGB32_Premultiplied);
    // The stepper face can use the same artwork at a bound. Make the
    // unavailable direction distinguishable against the Qt frame.
    painter->save();
    if (!enabled) painter->setOpacity(painter->opacity() * 0.5);
    painter->drawImage(QRectF(target), image,
                       QRectF(bounds.x * scale, bounds.y * scale, bounds.width * scale, bounds.height * scale));
    painter->restore();
    return true;
  }

public:
  ~NativeSpinStyle() override { nxs_control_destroy(stepper); }

  static void attach(QAbstractSpinBox *spin)
  {
    if (spin->property("nextspaceNativeControl").toBool() ||
        spin->property("nextspaceOriginalControl").toBool() ||
        spin->testAttribute(Qt::WA_StyleSheetTarget) ||
        qgetenv("NEXTSPACE_NATIVE_CONTROLS") == "off") return;
    QStyle *base = copyWidgetStyle(spin);
    if (!base) return;
    NXSControl *stepper = nxs_control_create(NXS_STEPPER, nullptr, nullptr, nullptr);
    const NXSSize size = stepper ? nxs_control_size(stepper) : NXSSize{};
    if (size.width < 1 || size.height < 1) {
      if (stepper) nxs_control_destroy(stepper);
      delete base;
      return;
    }
    auto *style = new NativeSpinStyle(base, stepper, size);
    style->setParent(spin);
    spin->setProperty("nextspaceNativeControl", true);
    spin->setStyle(style);
  }

  void drawComplexControl(ComplexControl which, const QStyleOptionComplex *option,
                          QPainter *painter, const QWidget *widget) const override
  {
    if (which == CC_SpinBox) {
      const auto *spin = qstyleoption_cast<const QStyleOptionSpinBox *>(option);
      if (spin && spin->buttonSymbols == QAbstractSpinBox::UpDownArrows &&
          spin->subControls.testFlag(SC_SpinBoxUp) && spin->subControls.testFlag(SC_SpinBoxDown) &&
          widget && !widget->property("nextspaceOriginalControl").toBool()) {
        // Keep the edit field, arrow rectangles and step behavior owned by Qt.
        // Paint each native half with its own bound and press state.
        QStyleOptionSpinBox field(*spin);
        field.subControls &= ~(SC_SpinBoxUp | SC_SpinBoxDown);
        QProxyStyle::drawComplexControl(which, &field, painter, widget);
        if (drawStep(*spin, SC_SpinBoxUp, painter, widget) &&
            drawStep(*spin, SC_SpinBoxDown, painter, widget)) return;
      }
    }
    QProxyStyle::drawComplexControl(which, option, painter, widget);
  }
};

class NativeChoiceStyle final : public QProxyStyle {
  NXSControl *control;
  bool compactChoice = false;
  mutable bool drewChoice = false;

  bool drawsNativeCaption(const QStyleOptionComboBox *choice, const QWidget *widget) const
  {
    const auto *combo = qobject_cast<const QComboBox *>(widget);
    // An outer Qt stylesheet may draw the label itself rather than call
    // CE_ComboBoxLabel on this proxy. Give that style the caption alone.
    return combo && combo->style() == this && combo->currentIndex() >= 0 && choice->currentIcon.isNull();
  }

  bool drawChoice(const QStyleOptionComboBox *choice, QPainter *painter,
                  const QWidget *widget) const
  {
    const int captionWidth = subControlRect(CC_ComboBox, choice, SC_ComboBoxEditField, widget).width();
    // Qt draws icon-bearing labels in the edit field, preserving the model's
    // icon and its disabled state. The GNUstep face remains the same.
    const QByteArray caption = drawsNativeCaption(choice, widget)
        ? choice->fontMetrics.elidedText(choice->currentText, Qt::ElideRight, captionWidth).toUtf8()
        : QByteArray();
    NXSControlConfig config{};
    config.size = sizeof(config);
    config.width = choice->rect.width();
    config.height = choice->rect.height();
    config.enabled = choice->state.testFlag(State_Enabled);
    config.value = -1;
    config.press = choice->state.testFlag(State_Sunken) ? NXS_PRESS_HELD : NXS_PRESS_RELEASED;
    if (!nxs_control_sync(control, &config) ||
        !nxs_control_popup_title(control, caption.isEmpty() ? "" : caption.constData()))
      return false;
    nxs_control_focus(control, choice->state.testFlag(State_HasFocus));
    const double scale = painter->device()->devicePixelRatioF();
    const NXSBitmap bitmap = nxs_control_draw(control, scale);
    if (!bitmap.pixels)
      return false;
    QImage image(bitmap.pixels, bitmap.width, bitmap.height, bitmap.stride,
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    painter->drawImage(choice->rect.topLeft(), image);
    return true;
  }

public:
  NativeChoiceStyle(QStyle *base, NXSControl *control) : QProxyStyle(base), control(control) {}
  ~NativeChoiceStyle() override { nxs_control_destroy(control); }

  static void attach(QComboBox *combo)
  {
    if (qobject_cast<QFontComboBox *>(combo) ||
        combo->property("nextspaceNativeChoice").toBool() ||
        combo->property("nextspaceOriginalControl").toBool() ||
        qgetenv("NEXTSPACE_NATIVE_CONTROLS") == "off") return;
    QStyle *base = copyWidgetStyle(combo);
    if (!base) return;
    NXSControl *control = nxs_control_create(NXS_POPUP, nullptr, nullptr, nullptr);
    if (!control) {
      delete base;
      return;
    }
    combo->setProperty("nextspaceNativeChoice", true);
    auto *style = new NativeChoiceStyle(base, control);
    style->setParent(combo);
    if (!combo->isEditable() && !combo->testAttribute(Qt::WA_StyleSheetTarget) &&
        combo->minimumWidth() == 0 && combo->minimumContentsLength() == 0 &&
        combo->sizeAdjustPolicy() == QComboBox::AdjustToContentsOnFirstShow) {
      // Keep the full preferred width. The closed label can elide when its
      // window needs to shrink, so the longest item needn't set the minimum.
      constexpr int compactCharacters = 8;
      QStyleOptionComboBox option;
      option.initFrom(combo);
      option.frame = combo->hasFrame();
      const QSize content(compactCharacters * option.fontMetrics.horizontalAdvance(QLatin1Char('X')),
                          option.fontMetrics.height());
      const int compactWidth = base->sizeFromContents(CT_ComboBox, &option, content, combo).width();
      if (combo->minimumSizeHint().width() > compactWidth) {
        combo->setMinimumContentsLength(compactCharacters);
        style->compactChoice = true;
      }
    }
    combo->setStyle(style);
  }

  int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                QStyleHintReturn *result) const override
  {
    if (hint == SH_ComboBox_Popup && compactChoice) {
      const auto *combo = qobject_cast<const QComboBox *>(widget);
      // Qt sizes a menu-style popup from its items and constrains it to the
      // screen. A compact closed field must still offer the full labels.
      if (combo && !combo->isEditable() && !combo->property("nextspaceOriginalControl").toBool())
        return 1;
    }
    return QProxyStyle::styleHint(hint, option, widget, result);
  }

  void drawComplexControl(ComplexControl which, const QStyleOptionComplex *option,
                          QPainter *painter, const QWidget *widget) const override
  {
    if (which == CC_ComboBox) {
      // Qt owns the list, its model and the activation and cancellation paths.
      const auto *choice = qstyleoption_cast<const QStyleOptionComboBox *>(option);
      drewChoice = choice && !choice->editable &&
          choice->direction == Qt::LeftToRight && widget &&
          !widget->testAttribute(Qt::WA_StyleSheetTarget) &&
          !widget->property("nextspaceOriginalControl").toBool() && drawChoice(choice, painter, widget);
      if (drewChoice) return;
    }
    QProxyStyle::drawComplexControl(which, option, painter, widget);
  }

  void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                   const QWidget *widget) const override
  {
    if (element == CE_ComboBoxLabel && drewChoice) {
      drewChoice = false;
      const auto *choice = qstyleoption_cast<const QStyleOptionComboBox *>(option);
      if (choice) {
        if (drawsNativeCaption(choice, widget)) return;
        QStyleOptionComboBox label(*choice);
        uint32_t normal, disabled;
        if (nxs_control_label_colors(&normal, &disabled)) {
          // The native focus ring does not change the button's background.
          // Use its label colors even when Qt requests highlighted text.
          for (auto role : {QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText}) {
            label.palette.setColor(role, QColor::fromRgb(normal));
            label.palette.setColor(QPalette::Disabled, role, QColor::fromRgb(disabled));
          }
        }
        painter->save();
        QProxyStyle::drawControl(element, &label, painter, widget);
        painter->restore();
        return;
      }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
  }
};

static void attachDocumentSelection(QWidget *widget)
{
  if (qgetenv("NEXTSPACE_NATIVE_CONTROLS")=="off" || widget->property("nextspaceOriginalControl").toBool()) return;
  QPalette palette=widget->palette();
  // A document can deliberately supply its own selection colors.
  if (widget->testAttribute(Qt::WA_SetPalette) &&
      (palette.isBrushSet(QPalette::Active,QPalette::Highlight) ||
       palette.isBrushSet(QPalette::Active,QPalette::HighlightedText))) return;
  NXSControl *view=nxs_control_create(NXS_TEXTAREA,nullptr,nullptr,nullptr);
  if (!view) return;
  NXSFieldAppearance face={};
  face.size=sizeof(face);
  bool ready=nxs_control_field_appearance(view,&face);
  nxs_control_destroy(view);
  if (!ready) return;
  palette.setColor(QPalette::Highlight,QColor::fromRgb(face.selection));
  palette.setColor(QPalette::HighlightedText,QColor::fromRgb(face.selected_text));
  widget->setPalette(palette);
}

class NativeButtonStyle final : public QProxyStyle {
  NXSControl *control = nullptr;
  const int kind;
  const bool tabClose;

  NativeButtonStyle(QStyle *base, int kind, bool tabClose)
    : QProxyStyle(base), kind(kind), tabClose(tabClose) {}

  bool paintButton(const QRect &rect, const NXSControlConfig &config, bool focused, QPainter *painter) const
  {
    if (!rect.isValid() || !nxs_control_sync(control, &config))
      return false;
    nxs_control_focus(control, focused);
    const double scale = painter->device()->devicePixelRatioF();
    const NXSBitmap bitmap = nxs_control_draw(control, scale);
    if (!bitmap.pixels)
      return false;
    QImage image(bitmap.pixels, bitmap.width, bitmap.height, bitmap.stride,
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    painter->drawImage(rect.topLeft(), image);
    return true;
  }

public:
  ~NativeButtonStyle() override { nxs_control_destroy(control); }

  static void attach(QAbstractButton *button)
  {
    if (button->property("nextspaceNativeControl").toBool() ||
        button->property("nextspaceOriginalControl").toBool() ||
        qgetenv("NEXTSPACE_NATIVE_CONTROLS") == "off")
      return;
    const auto *bar = qobject_cast<QTabBar *>(button->parentWidget());
    // QTabBar's internal close button has its own style. Format its close
    // indicator through the button adapter while Qt still owns the click.
    const bool tabClose = bar && button->inherits("CloseButton");
    int kind;
    const int requested = button->property("nextspaceControlKind").toInt();
    if (tabClose) {
      if (button->testAttribute(Qt::WA_SetStyle) || button->testAttribute(Qt::WA_StyleSheetTarget) ||
          bar->property("nextspaceOriginalControl").toBool() || !bar->styleSheet().isEmpty() ||
          !button->styleSheet().isEmpty()) return;
      kind = NXS_BUTTON;
    } else if (requested == NXS_BUTTON ||
               ((requested == NXS_CHECKBOX || requested == NXS_RADIO) && button->isCheckable()))
      kind = requested;
    else if (qobject_cast<QPushButton *>(button))
      kind = NXS_BUTTON;
    else if (qobject_cast<QCheckBox *>(button))
      kind = NXS_CHECKBOX;
    else if (qobject_cast<QRadioButton *>(button))
      kind = NXS_RADIO;
    else
      return;
    QStyle *base = copyWidgetStyle(button);
    if (!base)
      return;
    auto *style = new NativeButtonStyle(base, kind, tabClose);
    style->control = nxs_control_create(kind, nullptr, nullptr, nullptr);
    if (!style->control) {
      delete style;
      return;
    }
    button->setProperty("nextspaceNativeControl", true);
    style->setParent(button);
    button->setStyle(style);
  }

  void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget) const override
  {
    if (tabClose && element == PE_IndicatorTabClose && widget &&
        !widget->property("nextspaceOriginalControl").toBool()) {
      const bool enabled = option->state.testFlag(State_Enabled);
      const bool pressed = enabled && option->state.testFlag(State_Sunken);
      NXSControlConfig config{};
      config.size = sizeof(config);
      config.width = option->rect.width();
      config.height = option->rect.height();
      config.enabled = enabled;
      config.flags = NXS_CONTROL_BORDERLESS_BUTTON;
      config.press = pressed ? NXS_PRESS_HELD : NXS_PRESS_RELEASED;
      config.image_name = pressed ? "common_CloseH" : "common_Close";
      if (paintButton(option->rect, config, false, painter)) return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
  }

  void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                   const QWidget *widget) const override
  {
    const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option);
    const bool supported = (kind == NXS_BUTTON && element == CE_PushButton) ||
        (kind == NXS_CHECKBOX && element == CE_CheckBox) ||
        (kind == NXS_RADIO && element == CE_RadioButton);
    if (!tabClose && supported && button && button->direction == Qt::LeftToRight &&
        !(button->features & (QStyleOptionButton::Flat | QStyleOptionButton::HasMenu |
            QStyleOptionButton::CommandLinkButton)) &&
        (kind == NXS_BUTTON || button->icon.isNull()) &&
        widget && !widget->property("nextspaceOriginalControl").toBool()) {
      QString title;
      for (decltype(button->text.size()) index = 0; index < button->text.size(); ++index) {
        QChar character = button->text[index];
        if (character != u'&') {
          title.append(character);
        } else if (index + 1 < button->text.size() && button->text[index + 1] == u'&') {
          title.append(character);
          ++index;
        }
      }
      QByteArray text = title.toUtf8();
      NXSControlConfig config{};
      config.size = sizeof(config);
      config.width = button->rect.width();
      config.height = button->rect.height();
      config.enabled = button->state.testFlag(State_Enabled);
      config.state = button->state.testFlag(State_NoChange) ? -1 : button->state.testFlag(State_On);
      config.title = button->icon.isNull() ? text.constData() : "";
      config.flags = button->features.testFlag(QStyleOptionButton::DefaultButton)
          ? NXS_CONTROL_DEFAULT_BUTTON : 0;
      config.press = button->state.testFlag(State_Sunken) ? NXS_PRESS_HELD : NXS_PRESS_RELEASED;
      if (paintButton(button->rect, config, button->state.testFlag(State_HasFocus), painter)) {
        if (!button->icon.isNull())
          QProxyStyle::drawControl(CE_PushButtonLabel, option, painter, widget);
        return;
      }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
  }
};
