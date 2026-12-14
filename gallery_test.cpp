#include "host.hpp"
#include <QScrollBar>
#include <QStatusBar>
#include <QAccessible>
#include <QFileDialog>
#include <QTemporaryDir>
#include <QFile>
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
    QTemporaryDir directory;
    if (!directory.isValid()) return 1;
    const auto existing = directory.filePath("read me.md");
    QFile markdown(existing);
    if (!markdown.open(QIODevice::WriteOnly) || markdown.write("# Example") != 9) return 1;
    markdown.close();
    const auto destination = directory.filePath("new note.md");
    int fileReplies = 0;
    QJsonObject fileReply;
    Host files([&](const QJsonObject &event) -> QJsonArray {
        if (event["kind"].toString() == "file-dialog") {
            ++fileReplies;
            fileReply = event;
        }
        const auto id = event["id"].toString();
        if (event["kind"].toString() != "click") return {};
        if (id == "open") return {QJsonObject{{"action", "file-dialog"}, {"mode", "open"}, {"id", "open-note"},
            {"title", "Open Markdown"}, {"filter", "Markdown (*.md)"}, {"path", existing}}};
        if (id == "save") return {QJsonObject{{"action", "file-dialog"}, {"mode", "save"}, {"id", "save-note"},
            {"filter", "Markdown (*.md)"}, {"path", directory.filePath("new note")}, {"suffix", "md"}}};
        return {};
    });
    const auto fileSpec = QJsonDocument::fromJson(R"({"title":"Files","body":{"type":"row","children":[
          {"type":"button","id":"open","text":"Open"},{"type":"button","id":"save","text":"Save"}]}})");
    files.start(fileSpec.object());
    auto pick = [&](const QString &widgetId) -> QFileDialog* {
        QTest::mouseClick(files.widget(widgetId), Qt::LeftButton);
        if (!waitFor([&] { return files.findChild<QFileDialog*>() != nullptr; })) return nullptr;
        return files.findChild<QFileDialog*>();
    };
    auto *picker = pick("open");
    if (!picker || picker->fileMode() != QFileDialog::ExistingFile) return 1;
    auto *buttons = picker->findChild<QDialogButtonBox*>();
    if (!buttons || !buttons->button(QDialogButtonBox::Open)) return 1;
    QTest::mouseClick(buttons->button(QDialogButtonBox::Open), Qt::LeftButton);
    if (!waitFor([&] { return fileReplies == 1; }) || fileReply["text"].toString() != existing ||
        !fileReply["accepted"].toBool() || fileReply["id"].toString() != "open-note") return 1;

    picker = pick("save");
    if (!picker || picker->acceptMode() != QFileDialog::AcceptSave) return 1;
    buttons = picker->findChild<QDialogButtonBox*>();
    if (!buttons || !buttons->button(QDialogButtonBox::Save)) return 1;
    QTest::mouseClick(buttons->button(QDialogButtonBox::Save), Qt::LeftButton);
    if (!waitFor([&] { return fileReplies == 2; }) || fileReply["text"].toString() != destination ||
        !fileReply["accepted"].toBool() || QFileInfo::exists(destination)) return 1;

    picker = pick("open");
    if (!picker) return 1;
    QTest::keyClick(picker, Qt::Key_Escape);
    if (!waitFor([&] { return fileReplies == 3; }) || fileReply["accepted"].toBool() ||
        !fileReply["text"].isString() || !fileReply["text"].toString().isEmpty()) return 1;
    files.close();
    for (const bool duplicate : {false, true}) {
        Host rejected([duplicate](const QJsonObject &event) -> QJsonArray {
            if (event["kind"].toString() != "ready") return {};
            const QJsonObject dialog{{"action","file-dialog"},{"id","test"},{"mode",duplicate ? "open" : "invalid"}};
            return duplicate ? QJsonArray{dialog, dialog} : QJsonArray{dialog};
        });
        rejected.start(fileSpec.object());
        const auto expected = duplicate ? "a dialog is already open" : "file-dialog mode must be open or save";
        if (!waitFor([&] { return rejected.error() == expected; })) return 1;
        rejected.close();
    }
    const auto statusSpec = QJsonDocument::fromJson(R"({"title":"Status demo","width":360,"height":120,
        "body":{"type":"button","id":"update-status","text":"Update"},
        "status_bar":{"message":{"type":"label","id":"message","text":"Ready","accessible_name":"Action status"},
        "stats":[{"type":"label","id":"words","text":"0 words"}]}})");
    const QString longMessage = "<b>" + QString(400, QChar('X')) + "</b>";
    Host withStatus([&](const QJsonObject &event) -> QJsonArray {
        if (event["kind"].toString() != "click") return {};
        return {QJsonObject{{"id","message"},{"text",longMessage}},
                QJsonObject{{"id","words"},{"text","42 words"}}};
    });
    withStatus.start(statusSpec.object());
    auto *barStatus = withStatus.findChild<QStatusBar *>("jqt-status-bar");
    auto *message = qobject_cast<QLabel *>(withStatus.widget("message"));
    auto *words = qobject_cast<QLabel *>(withStatus.widget("words"));
    if (!barStatus || !message || !words || !barStatus->isAncestorOf(message) ||
        !barStatus->isAncestorOf(words) || barStatus->accessibleName() != "Window status") return 1;
    const auto previousMinWidth = withStatus.minimumSizeHint().width();
    QTest::mouseClick(withStatus.widget("update-status"), Qt::LeftButton);
    if (!waitFor([&] { return words->text() == "42 words"; })) return 1;
    auto *access = QAccessible::queryAccessibleInterface(message);
    if (!access || access->text(QAccessible::Name) != "Action status" ||
        access->text(QAccessible::Description) != longMessage ||
        message->textFormat() != Qt::PlainText || withStatus.minimumSizeHint().width() > previousMinWidth + 32 ||
        !words->isVisible() || words->geometry().right() > barStatus->width() ||
        host.findChild<QStatusBar *>()) return 1;
    withStatus.close();

    try {
        Host conflicting([](const QJsonObject &) { return QJsonArray{}; });
        auto duplicate = QJsonDocument::fromJson(R"({"body":{"type":"label","id":"dup"},
            "status_bar":{"stats":[{"type":"label","id":"dup"}]}})");
        conflicting.start(duplicate.object());
        return 1;
    } catch (const std::runtime_error &error) {
        if (!QString::fromUtf8(error.what()).contains("duplicate widget id")) return 1;
    }
    int activations = 0, changes = 0, unexpectedActivations = 0;
    QString text;
    for (int n = 1; n <= 130; ++n) text += QString("Line %1\n").arg(n);
    Host navigation([&](const QJsonObject &event) -> QJsonArray {
        const auto kind = event["kind"].toString();
        if (kind == "change") ++changes;
        if (kind == "activate" && event["id"] != "outline") ++unexpectedActivations;
        if (event["id"] == "show-outline")
            return {QJsonObject{{"id","outline"},{"visible",true},{"focus",true}}};
        if (kind == "activate" && event["id"] == "outline" && event["index"].toInt(-1) == 0) {
            ++activations;
            return {QJsonObject{{"id","body"},{"line",90},{"focus",true}}};
        }
        return {};
    });
    const auto editor = QJsonObject{{"type","editor"},{"id","body"},{"text",text},{"stretch",1}};
    const auto outline = QJsonObject{{"type","listbox"},{"id","outline"},{"items",QJsonArray{"Line 90"}},
        {"selected",0},{"activate",true},{"visible",false}};
    const auto plain = QJsonObject{{"type","listbox"},{"id","plain-list"},{"items",QJsonArray{"No activation"}},
        {"selected",0}};
    const auto toggle = QJsonObject{{"type","button"},{"id","show-outline"},{"text","Show outline"}};
    navigation.start(QJsonObject{{"title","Editor navigation"},{"width",460},{"height",220},
        {"body",QJsonObject{{"type","row"},{"children",QJsonArray{toggle, outline, plain, editor}}}}});
    navigation.activateWindow();
    auto *navEditor = qobject_cast<QPlainTextEdit *>(navigation.widget("body"));
    auto *navList = qobject_cast<QListWidget *>(navigation.widget("outline"));
    if (!navEditor || !navList || navList->isVisible()) return 1;
    QTest::mouseClick(navigation.widget("show-outline"), Qt::LeftButton);
    if (!waitFor([&] { return navList->isVisible() && navList->hasFocus(); })) return 1;
    QTest::keyClick(navList, Qt::Key_Return);
    if (!waitFor([&] { return activations == 1 && navEditor->hasFocus(); }) ||
        navEditor->textCursor().blockNumber() != 89 || navEditor->textCursor().positionInBlock() != 0 ||
        navEditor->verticalScrollBar()->value() <= 0 ||
        !navEditor->viewport()->rect().intersects(navEditor->cursorRect()) ||
        navEditor->toPlainText() != text || navEditor->document()->isModified() || changes != 0) return 1;
    navList->setFocus();
    QTest::keyClick(navList, Qt::Key_Return);
    if (!waitFor([&] { return activations == 2; })) return 1;
    auto *optOut = navigation.widget("plain-list");
    optOut->setFocus();
    QTest::keyClick(optOut, Qt::Key_Return);
    QTest::qWait(10);
    if (activations != 2 || changes != 0 || unexpectedActivations != 0) return 1;
    navigation.close();

    for (const double invalid : {0.0, 1.5, 3.0}) {
        Host rejected([invalid](const QJsonObject &) -> QJsonArray {
            return {QJsonObject{{"id","short-editor"},{"line",invalid}}};
        });
        rejected.start(QJsonObject{{"body",QJsonObject{{"type","editor"},{"id","short-editor"},{"text","One\nTwo"}}}});
        if (!waitFor([&] { return rejected.error() == "line must be an integer within bounds"; })) return 1;
        rejected.close();
    }

    qInfo("Native Qt gallery click-and-change flow passed");
    return 0;
}
