#include "host.hpp"
#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QCheckBox>
#include <QTest>
#include <functional>

namespace {
bool waitFor(std::function<bool()> condition)
{
    for (int i=0; i<250 && !condition(); ++i) QTest::qWait(20);
    return condition();
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc < 3 || argc > 4) {
        qCritical("usage: jqt-gallery-test /path/to/ject examples/gallery.ject [screenshot.png]");
        return 2;
    }
    Host host(QString::fromLocal8Bit(argv[1]), {QString::fromLocal8Bit(argv[2])});
    if (!waitFor([&] { return host.isBuilt() && !host.isPending(); })) return 1;
    auto list = qobject_cast<QListWidget*>(host.widget("templates"));
    auto title = qobject_cast<QLineEdit*>(host.widget("title"));
    auto note = qobject_cast<QPlainTextEdit*>(host.widget("note"));
    auto status = qobject_cast<QLabel*>(host.widget("status"));
    auto checkbox = qobject_cast<QCheckBox*>(host.widget("priority"));
    auto preview = qobject_cast<QTextBrowser*>(host.widget("preview"));
    auto apply = qobject_cast<QPushButton*>(host.widget("apply"));
    if (!list || !title || !note || !status || !checkbox || !preview || !apply || list->currentRow() != 0) return 1;

    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualItemRect(list->item(1)).center());
    if (!waitFor([&] { return title->text() == "Weekly review"; })) return 1;
    if (note->toPlainText() != "- Wins\n- Next steps") return 1;
    title->setFocus();
    QTest::keyClick(title, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClicks(title, "Native Qt review");
    QTest::mouseClick(checkbox, Qt::LeftButton, Qt::NoModifier, QPoint(8, checkbox->height()/2));
    QTest::mouseClick(apply, Qt::LeftButton);
    if (!waitFor([&] { return status->text() == "Preview refreshed (priority)"; })) return 1;
    if (!preview->toPlainText().contains("Native Qt review") || !preview->toPlainText().contains("Next steps")) return 1;
    if (argc == 4 && !host.grab().save(QString::fromLocal8Bit(argv[3]))) return 1;
    qInfo("Native C++ Qt/Ject gallery flow passed");
    return 0;
}
