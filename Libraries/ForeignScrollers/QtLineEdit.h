/* Render standard Qt line edits with the shared GNUstep field editor.
 * The original QLineEdit owns input, validation, selection and clipboard.
 * GPL-2.0-or-later. */
#pragma once
#include <QCoreApplication>
#include <QInputMethodEvent>
#include <QMouseEvent>
#include <QPointer>

class NativeLineEditStyle final : public QProxyStyle {
  NXSControl *field;
  int nativeHeight;
  mutable NXSControl *editor=nullptr;
  mutable int editorKind=0;
  mutable const QStyleOption *paintedPanel=nullptr;
  bool preediting=false;
  bool forwarding=false;
  bool applicationAppearance=false;
  NativeLineEditStyle(QStyle *base,NXSControl *field,int height)
      : QProxyStyle(base),field(field),nativeHeight(height) {}

public:
  ~NativeLineEditStyle() override
  {
    if (editor) nxs_control_destroy(editor);
    nxs_control_destroy(field);
  }

  static void attach(QLineEdit *entry)
  {
    if (entry->property("nextspaceNativeControl").toBool() ||
        entry->property("nextspaceOriginalControl").toBool() ||
        qgetenv("NEXTSPACE_NATIVE_CONTROLS")=="off") return;
    bool custom=entry->testAttribute(Qt::WA_SetFont) || entry->testAttribute(Qt::WA_SetPalette);
    QStyle *base=copyWidgetStyle(entry);
    if (!base) return;
    NXSControl *field=nxs_control_create(NXS_TEXTFIELD,nullptr,nullptr,nullptr);
    if (!field) { delete base; return; }
    NXSFieldAppearance face{};
    face.size=sizeof(face);
    if (nxs_control_field_appearance(field,&face)) {
      if (!entry->testAttribute(Qt::WA_SetFont)) {
        QFont font=entry->font();
        font.setFamily(QString::fromUtf8(face.font_family));
        font.setPixelSize(qRound(face.font_size));
        entry->setFont(font);
      }
      if (!entry->testAttribute(Qt::WA_SetPalette)) {
        QPalette palette=entry->palette();
        palette.setColor(QPalette::Text,QColor::fromRgb(face.text));
        palette.setColor(QPalette::Disabled,QPalette::Text,QColor::fromRgb(face.disabled_text));
        palette.setColor(QPalette::Highlight,QColor::fromRgb(face.selection));
        palette.setColor(QPalette::HighlightedText,QColor::fromRgb(face.selected_text));
        entry->setPalette(palette);
      }
    }
    auto *style=new NativeLineEditStyle(base,field,qRound(face.height));
    style->applicationAppearance=custom;
    style->setParent(entry);
    entry->setProperty("nextspaceNativeControl",true);
    entry->setStyle(style);
    entry->installEventFilter(style);
  }

  QSize sizeFromContents(ContentsType type,const QStyleOption *option,const QSize &content,
                         const QWidget *widget) const override
  {
    QSize size=QProxyStyle::sizeFromContents(type,option,content,widget);
    if (type==CT_LineEdit && nativeHeight>0)
      size.setHeight(qMax(nativeHeight,content.height()));
    return size;
  }

  bool syncEditor(const QLineEdit *entry) const
  {
    if (!entry || preediting || applicationAppearance || !entry->hasFrame() ||
        entry->property("nextspaceOriginalControl").toBool() || entry->isClearButtonEnabled() ||
        !entry->actions().isEmpty() || !entry->textMargins().isNull() ||
        !entry->inputMask().isEmpty()) return false;
    QLineEdit::EchoMode echo=entry->echoMode();
    if (echo!=QLineEdit::Normal && echo!=QLineEdit::Password) return false;
    int kind=echo==QLineEdit::Password ? NXS_PASSWORD : NXS_TEXTFIELD;
    if (!editor || editorKind!=kind) {
      NXSControl *replacement=nxs_control_create(kind,nullptr,nullptr,nullptr);
      if (!replacement) return false;
      if (editor) nxs_control_destroy(editor);
      editor=replacement;
      editorKind=kind;
    }
    NXSControlConfig config{};
    config.size=sizeof(config);
    config.width=entry->width();
    config.height=entry->height();
    config.enabled=entry->isEnabled();
    config.flags=NXS_CONTROL_EXTERNAL_SELECTION;
    Qt::Alignment alignment=visualAlignment(entry->layoutDirection(),entry->alignment());
    if (alignment.testFlag(Qt::AlignRight)) config.flags|=NXS_CONTROL_TEXT_RIGHT;
    if (alignment.testFlag(Qt::AlignHCenter)) config.flags|=NXS_CONTROL_TEXT_CENTER;
    if (entry->layoutDirection()==Qt::RightToLeft) config.flags|=NXS_CONTROL_TEXT_RTL;
    if (!nxs_control_sync(editor,&config)) return false;
    if (nxs_control_focused(editor)!=entry->hasFocus()) nxs_control_focus(editor,entry->hasFocus());
    QByteArray placeholder=entry->placeholderText().toUtf8();
    nxs_control_text_placeholder(editor,placeholder.constData());
    QByteArray text=echo==QLineEdit::Password ? QByteArray(entry->displayText().size(),'*') :
                                                entry->displayText().toUtf8();
    if (text.contains('\0')) return false;
    NXSTextModel model{};
    model.size=sizeof(model);
    model.text=text.constData();
    model.editable=!entry->isReadOnly();
    int start=entry->selectionStart();
    model.selection_start=start<0 ? entry->cursorPosition() : start;
    model.selection_length=start<0 ? 0 : entry->selectionEnd()-start;
    return nxs_control_text_sync(editor,&model);
  }

  QRect subElementRect(SubElement element,const QStyleOption *option,
                       const QWidget *widget) const override
  {
    QRect r=QProxyStyle::subElementRect(element,option,widget);
    if (element==SE_LineEditContents && option==paintedPanel && widget &&
        widget->testAttribute(Qt::WA_WState_InPaintEvent)) {
      paintedPanel=nullptr;
      // QLineEdit clips its own text to this rect immediately after drawing
      // the panel. Preserve its layout width and vertical center for hit tests
      // and IME geometry. Subclasses can still paint their additional content.
      return QRect(r.x(),r.y()+r.height()/2,r.width(),0);
    }
    return r;
  }

  bool eventFilter(QObject *object,QEvent *event) override
  {
    auto *entry=qobject_cast<QLineEdit *>(object);
    if (!entry) return false;
    if (event->type()==QEvent::Paint) paintedPanel=nullptr;
    if (event->type()==QEvent::InputMethod)
      preediting=!static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
    if (event->type()==QEvent::FocusOut) preediting=false;
    bool moving=event->type()==QEvent::MouseMove;
    if (forwarding || (!moving && event->type()!=QEvent::MouseButtonPress &&
        event->type()!=QEvent::MouseButtonRelease && event->type()!=QEvent::MouseButtonDblClick))
      return false;
    auto *mouse=static_cast<QMouseEvent *>(event);
    if ((moving ? !mouse->buttons().testFlag(Qt::LeftButton) : mouse->button()!=Qt::LeftButton) ||
        !entry->hasFocus() || !syncEditor(entry)) return false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QPointF pos=mouse->position(),scene=mouse->scenePosition(),global=mouse->globalPosition();
#else
    QPointF pos=mouse->localPos(),scene=mouse->windowPos(),global=mouse->screenPos();
#endif
    uint64_t index=0;
    if (!nxs_control_text_index_at_point(editor,pos.x(),pos.y(),&index)) return false;
    int oldX=qRound(pos.x()),y=qRound(pos.y());
    if (entry->cursorPositionAt(QPoint(oldX,y))==int(index)) return false;
    // Keep Qt's ordinary click, double-click and drag gestures. Translate the
    // point to the closest position in Qt's own current (possibly bidi) layout.
    int best=-1;
    int x=qBound(0,oldX,entry->width()-1);
    for (int distance=0;distance<entry->width() && best<0;distance++) {
      int left=x-distance,right=x+distance;
      if (left>=0 && entry->cursorPositionAt(QPoint(left,y))==int(index)) best=left;
      else if (right<entry->width() && entry->cursorPositionAt(QPoint(right,y))==int(index)) best=right;
    }
    if (best<0) return false;
    QPointF delta(best-pos.x(),0);
    QMouseEvent translated(mouse->type(),pos+delta,scene+delta,global,
                           mouse->button(),mouse->buttons(),mouse->modifiers(),
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                           mouse->pointingDevice());
#else
                           mouse->source());
#endif
    translated.setTimestamp(mouse->timestamp());
    QPointer<NativeLineEditStyle> alive(this);
    forwarding=true;
    QCoreApplication::sendEvent(entry,&translated);
    if (alive) forwarding=false;
    event->setAccepted(translated.isAccepted());
    return true;
  }

  static bool drawField(NXSControl *control,QPainter *painter,const QPoint &origin,const QWidget *widget)
  {
    double scale=painter->device()->devicePixelRatioF();
    const QWidget *window=widget->window();
    QPoint position=widget->mapTo(window,origin);
    NXSPoint offset{};
    NXSBitmap bitmap=nxs_control_draw_placed(control,scale,
        {double(position.x()),double(position.y())},{double(window->width()),double(window->height())},&offset);
    if (!bitmap.pixels) return false;
    QImage image(bitmap.pixels,bitmap.width,bitmap.height,bitmap.stride,QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    painter->save();
    painter->setClipRect(widget->rect(),Qt::IntersectClip);
    painter->setRenderHint(QPainter::SmoothPixmapTransform,false);
    painter->drawImage(QPointF(origin)+QPointF(offset.x,offset.y),image);
    painter->restore();
    return true;
  }

  void drawPrimitive(PrimitiveElement element,const QStyleOption *option,QPainter *painter,
                     const QWidget *widget) const override
  {
    const auto *frame=qstyleoption_cast<const QStyleOptionFrame *>(option);
    if (element==PE_PanelLineEdit && frame && frame->lineWidth>0 && widget &&
        !widget->property("nextspaceOriginalControl").toBool()) {
      paintedPanel=nullptr;
      if (widget->testAttribute(Qt::WA_WState_InPaintEvent) &&
          syncEditor(qobject_cast<const QLineEdit *>(widget)) && drawField(editor,painter,frame->rect.topLeft(),widget)) {
        paintedPanel=option;
        return;
      }
      NXSControlConfig config{};
      config.size=sizeof(config);
      config.width=frame->rect.width();
      config.height=frame->rect.height();
      config.enabled=frame->state.testFlag(State_Enabled);
      if (nxs_control_sync(field,&config) && drawField(field,painter,frame->rect.topLeft(),widget)) return;
    }
    QProxyStyle::drawPrimitive(element,option,painter,widget);
  }
};
