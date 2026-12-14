#include "host.hpp"
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QApplication>
#include <QJsonDocument>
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
    int menuEvents = 0;
    Host host([&](const QJsonObject &event) -> QJsonArray {
        const auto values = event["values"].toObject();
        if (event["kind"].toString() == "action") {
            ++menuEvents;
            if (event["id"].toString() == "menu-find")
                return {QJsonObject{{"id","title"},{"focus",true}}};
            if (event["id"].toString() == "menu-disable")
                return {QJsonObject{{"action_id","menu-find"},{"enabled",false}}};
        }
        if (event["id"].toString() == "templates" && event["index"].toInt() == 1)
            return {QJsonObject{{"id","title"},{"text","Weekly review"}},
                    QJsonObject{{"id","note"},{"text","- Wins\n- Next steps"}}};
        if (event["id"].toString() == "apply") {
            const auto status = values["priority"].toBool() ? "Preview refreshed (priority)" : "Preview refreshed";
            const auto md = "## " + values["title"].toString() + "\n\n" + values["note"].toString();
            return {QJsonObject{{"id","status"},{"text",status}},QJsonObject{{"id","preview"},{"markdown",md}}};
        }
        return {};
    });
    const auto spec = QJsonDocument::fromJson(R"({
        "title":"JQt Widget Gallery","width":800,"height":460,
        "menus":[{"title":"&Edit","items":[{"id":"menu-find","text":"&Find","shortcut":"Ctrl+F"},
        {"separator":true},{"id":"menu-disable","text":"Disable Find"}]}],"body":{"type":"splitter","children":[
          {"type":"column","children":[{"type":"listbox","id":"templates","items":["Blank note","Weekly review"],"selected":0,"stretch":1},{"type":"label","id":"status","text":"Ready"}]},
          {"type":"column","children":[{"type":"input","id":"title"},{"type":"editor","id":"note","stretch":1},
          {"type":"checkbox","id":"priority","text":"Priority"},{"type":"button","id":"apply","text":"Refresh preview"},
          {"type":"preview","id":"preview","stretch":1}]}]}})");
    host.start(spec.object());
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
    auto *bar = host.menuBar();
    auto *menu = bar->actions().first()->menu();
    auto *find = menu->actions().first();
    auto *disable = menu->actions().last();
    if (!find || !disable || !menu->actions().at(1)->isSeparator()) return 1;
    host.activateWindow();
    QTest::qWait(30);
    note->setFocus();
    QTest::keyClick(note, Qt::Key_F, Qt::ControlModifier);
    if (!waitFor([&] { return title->hasFocus() && menuEvents == 1; })) { qCritical() << "shortcut focus" << menuEvents << title->hasFocus() << host.isActiveWindow(); return 1; }
    QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, bar->actionGeometry(bar->actions().first()).center());
    if (!waitFor([&] { return menu->isVisible(); })) { qCritical() << "menu not visible"; return 1; }
    menu->hide();
    disable->trigger();
    if (!waitFor([&] { return menuEvents == 2 && !find->isEnabled(); })) { qCritical() << "menu click" << menuEvents; return 1; }
    QTest::keyClick(title, Qt::Key_F, Qt::ControlModifier);
    QTest::qWait(50);
    if (menuEvents != 2) return 1;
    try {
        Host conflicting([](const QJsonObject &) { return QJsonArray{}; });
        auto duplicate = QJsonDocument::fromJson(R"({"body":{"type":"label","id":"v"},"menus":[
              {"title":"File","items":[{"id":"a","text":"A","shortcut":"Ctrl+S"}]},
              {"title":"Other","items":[{"id":"b","text":"B","shortcut":"ctrl+s"}]}]})");
        conflicting.start(duplicate.object());
        return 1;
    } catch (const std::runtime_error &error) {
        if (!QString::fromUtf8(error.what()).contains("duplicate menu shortcut")) return 1;
    }

    QApplication::setQuitOnLastWindowClosed(false);
    int requests = 0;
    QString selection;
    Host protectedWindow([&](const QJsonObject &event) -> QJsonArray {
        if (event["kind"].toString() == "close-request") {
            ++requests;
            if (requests == 1) return {}; // No explicit approval: keep it open.
            return {QJsonObject{{"action", "confirm"}, {"id", "dirty"}, {"text", "Save changes?"},
                {"buttons", QJsonArray{"save", "discard", "cancel"}}, {"default", "cancel"}}};
        }
        if (event["kind"].toString() == "confirm" && event["id"].toString() == "dirty") {
            selection = event["text"].toString();
            if (selection == "discard") return {QJsonObject{{"action", "close"}}};
        }
        return {};
    });
    const auto guard = QJsonDocument::fromJson(R"({"confirm_close":true,"body":{"type":"label","id":"dirty-note","text":"Unsaved note"}})");
    protectedWindow.start(guard.object());
    protectedWindow.close();
    protectedWindow.close();
    if (!waitFor([&] { return requests == 1; }) || !protectedWindow.isVisible()) return 1;
    protectedWindow.close();
    if (!waitFor([&] { return protectedWindow.findChild<QMessageBox*>() != nullptr; })) return 1;
    auto confirm = protectedWindow.findChild<QMessageBox*>();
    if (confirm->defaultButton() != confirm->button(QMessageBox::Cancel)) return 1;
    protectedWindow.close(); // Must not enqueue another request while modal is open.
    QTest::keyClick(confirm, Qt::Key_Escape);
    if (!waitFor([&] { return selection == "cancel"; }) || !protectedWindow.isVisible() || requests != 2) return 1;

    protectedWindow.close();
    if (!waitFor([&] { return protectedWindow.findChild<QMessageBox*>() != nullptr; })) return 1;
    confirm = protectedWindow.findChild<QMessageBox*>();
    QTest::mouseClick(confirm->button(QMessageBox::Discard), Qt::LeftButton);
    if (!waitFor([&] { return !protectedWindow.isVisible(); }) || selection != "discard" || requests != 3) return 1;
    host.close();
    if (host.isVisible()) return 1; // No guard is the unchanged default.
    qInfo("Native Qt gallery click-and-change flow passed");
    return 0;
}
