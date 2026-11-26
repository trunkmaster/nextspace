/* Exercise the installed Qt style through ordinary QLineEdit subclasses. */
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMap>
#include <QSaveFile>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

class DerivedEntry : public QLineEdit {};

int main(int argc, char **argv)
{
  QApplication application(argc, argv);
  if (argc != 2 && argc != 3) return 2;
  const QDir output(QString::fromLocal8Bit(argv[1]));
  QWidget window;
  window.setWindowTitle(QStringLiteral("NXS Shared Field Qt%1").arg(QT_VERSION_MAJOR));
  if (argc == 3) {
    QColor background(QString::fromLocal8Bit(argv[2]));
    if (!background.isValid()) return 2;
    QPalette palette = window.palette();
    palette.setColor(QPalette::Window, background);
    window.setPalette(palette);
    window.setAutoFillBackground(true);
  }
  QVBoxLayout layout(&window);
  QMap<QString, QLineEdit *> entries;
  for (const QString &role : {"derived", "icon", "password", "disabled", "rtl", "natural"}) {
    QLineEdit *entry = role == "derived" ? new DerivedEntry : new QLineEdit;
    entry->setText(QStringLiteral("sample"));
    entry->setFixedWidth(220);
    if (role != "natural") entry->setFixedHeight(36);
    if (role == "icon") {
      QAction *action=entry->addAction(window.style()->standardIcon(QStyle::SP_FileIcon), QLineEdit::LeadingPosition);
      QObject::connect(action,&QAction::triggered,entry,[entry] { entry->setText("clicked"); });
    }
    if (role == "password") entry->setEchoMode(QLineEdit::Password);
    if (role == "disabled") entry->setEnabled(false);
    if (role == "rtl") {
      entry->setLayoutDirection(Qt::RightToLeft);
      entry->setAlignment(Qt::AlignRight);
    }
    layout.addWidget(entry);
    entries.insert(role, entry);
  }
  QTimer timer;
  QObject::connect(&timer, &QTimer::timeout, [&] {
    if (output.exists("finish")) { application.quit(); return; }
    QJsonObject state;
    for (auto i = entries.constBegin(); i != entries.constEnd(); ++i) {
      QLineEdit *entry = i.value();
      QPoint pos = entry->mapTo(&window, QPoint());
      QJsonObject row;
      row["rect"] = QJsonArray{pos.x(), pos.y(), entry->width(), entry->height()};
      row["frame"] = entry->property("nextspaceNativeControl").toBool();
      row["focus"] = entry->hasFocus();
      row["selectionLength"] = entry->selectedText().size();
      row["value"] = i.key() == "password" ? QJsonValue(int(entry->text().size())) : QJsonValue(entry->text());
      state.insert(i.key(),row);
    }
    QSaveFile file(output.filePath("state.json"));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(state).toJson()) < 0 || !file.commit())
      application.exit(1);
  });
  timer.start(60);
  QTimer::singleShot(120000, &application, &QApplication::quit);
  window.show();
  QTimer::singleShot(0, &window, [&] {
    auto *entry = new DerivedEntry;
    entry->setText(QStringLiteral("sample"));
    entry->setFixedSize(220, 36);
    layout.addWidget(entry);
    entries.insert(QStringLiteral("late"), entry);
    entry->show();
    window.adjustSize();
  });
  return application.exec();
}
