#include "host.hpp"
#include <QApplication>
#include <QTimer>
#include <QStatusBar>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QCloseEvent>
#include <QMenu>
#include <QMenuBar>
#include <QKeySequence>
#include <QSet>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextCursor>
#include <QCheckBox>
#include <QBoxLayout>
#include <QSplitter>
#include <QJsonDocument>
#include <QJsonArray>
#include <QTextDocument>
#include <QDebug>
#include <cmath>

namespace {
[[noreturn]] void bad(const QString &s) { throw std::runtime_error(s.toUtf8().constData()); }

QString str(const QJsonObject &o, const QString &key, const QString &fallback = {})
{
    if (!o.contains(key)) return fallback;
    if (!o[key].isString()) bad(key + " must be a string");
    return o[key].toString();
}

int integer(const QJsonObject &o, const QString &k, int fallback, int min, int max)
{
    if (!o.contains(k)) return fallback;
    const auto v = o[k].toDouble(NAN);
    if (!std::isfinite(v) || std::trunc(v) != v || v < min || v > max)
        bad(k + " must be an integer within bounds");
    return int(v);
}

bool boolean(const QJsonObject &o, const QString &key)
{
    if (!o[key].isBool()) bad(key + " must be boolean");
    return o[key].toBool();
}

QJsonArray array(const QJsonObject &o, const QString &key)
{
    if (!o[key].isArray()) bad(key + " must be an array");
    return o[key].toArray();
}

QJsonObject object(const QJsonValue &v)
{
    if (!v.isObject()) bad("expected a JSON object");
    return v.toObject();
}
}

Host::Host(Callback handler) : callback(std::move(handler)) {}

void Host::start(const QJsonObject &spec) {
    if (built) bad("window was already created");
    if (spec.contains("confirm_close")) confirmClose = boolean(spec, "confirm_close");
    setWindowTitle(str(spec, "title", "JQt"));
    resize(integer(spec, "width", 800, 1, 10000), integer(spec, "height", 600, 1, 10000));
    setCentralWidget(build(object(spec["body"]), 0));
    if (spec.contains("menus")) buildMenus(array(spec, "menus"));
    if (spec.contains("status_bar")) buildStatusBar(object(spec["status_bar"]));
    built = true;
    show();
    QTimer::singleShot(0, this, [this] { sendEvent({}, "ready"); });
}

void Host::fail(const QString &reason)
{
    if (failed) return;
    failed = true;
    failure = reason;
    qCritical().noquote() << "jqt:" << reason;
    QCoreApplication::exit(1);
}

void Host::buildStatusBar(const QJsonObject &spec)
{
    auto *bar = statusBar();
    bar->setObjectName("jqt-status-bar");
    bar->setAccessibleName(str(spec, "accessible_name", "Window status"));
    bar->setSizeGripEnabled(false);
    const auto statusLabel = [this](const QJsonValue &value) {
        const auto node = object(value);
        if (str(node, "type") != "label") bad("status_bar accepts only qt.label widgets");
        auto *label = static_cast<QLabel*>(build(node, 0));
        label->setTextInteractionFlags(Qt::NoTextInteraction);
        return label;
    };
    if (spec.contains("message")) {
        auto *message = statusLabel(spec["message"]);
        message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        bar->addWidget(message, 1);
    }
    if (spec.contains("stats")) {
        const auto stats = array(spec, "stats");
        if (stats.size() > 16) bad("status_bar supports at most 16 stats");
        for (const auto &item : stats)
            bar->addPermanentWidget(statusLabel(item));
    }
}

void Host::buildMenus(const QJsonArray &menus)
{
    if (menus.size() > 32) bad("too many menus");
    QSet<QString> shortcuts;
    // Leave common editing and window-manager chords to the widgets/window.
    const QSet<QString> reserved{"Ctrl+A", "Ctrl+C", "Ctrl+V", "Ctrl+X", "Ctrl+Z",
        "Ctrl+Y", "Ctrl+Shift+Z", "Ctrl+Insert", "Shift+Insert", "Shift+Delete",
        "Alt+F4", "Alt+Space"};
    auto *bar = menuBar();
    bar->setNativeMenuBar(false);
    for (const auto &entry : menus) {
        const auto menuSpec = object(entry);
        const auto title = str(menuSpec, "title");
        if (title.trimmed().isEmpty()) bad("menu title is required");
        auto *menu = bar->addMenu(title);
        const auto items = array(menuSpec, "items");
        if (items.size() > 128) bad("too many items in one menu");
        for (const auto &entry : items) {
            const auto item = object(entry);
            if (item.contains("separator") && boolean(item, "separator")) {
                if (item.size() != 1) bad("menu separator cannot have other fields");
                menu->addSeparator();
                continue;
            }
            const auto id = str(item, "id");
            const auto text = str(item, "text");
            if (id.trimmed().isEmpty() || text.trimmed().isEmpty() || menuActions.contains(id))
                bad("empty or duplicate menu action id, or empty action text");
            auto *action = menu->addAction(text);
            action->setObjectName(id);
            menuActions.insert(id, action);
            if (item.contains("enabled")) action->setEnabled(boolean(item, "enabled"));
            const auto key = str(item, "shortcut");
            if (!key.isEmpty()) {
                const auto seq = QKeySequence::fromString(key, QKeySequence::PortableText);
                const auto canonical = seq.toString(QKeySequence::PortableText);
                const auto mods = seq[0].keyboardModifiers();
                if (seq.count() != 1 || seq[0].key() == Qt::Key_unknown ||
                    (mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == 0 ||
                    canonical.isEmpty() || shortcuts.contains(canonical) || reserved.contains(canonical))
                    bad("invalid, reserved, or duplicate menu shortcut: " + key);
                shortcuts.insert(canonical);
                action->setShortcut(seq);
                action->setShortcutContext(Qt::WindowShortcut);
            }
            connect(action, &QAction::triggered, this, [this,id] { sendEvent(id, "action"); });
        }
    }
}

void Host::closeEvent(QCloseEvent *event)
{
    if (!confirmClose || forceClose) {
        QMainWindow::closeEvent(event);
        return;
    }
    event->ignore();
    if (closeQueued || dialogOpen || failed) return;
    closeQueued = true;
    // Leave Qt's closeEvent before notifying Ject; an approved patch can then
    // issue close() without re-entering Qt's outer close traversal.
    QTimer::singleShot(0, this, [this] {
        closeQueued = false;
        if (isVisible() && !dialogOpen && !failed) sendEvent({}, "close-request");
    });
}

void Host::confirm(const QJsonObject &o)
{
    if (dialogOpen) bad("a confirmation dialog is already open");
    using B = QMessageBox::StandardButton;
    const QHash<QString, B> buttonMap{{"save", B::Save}, {"discard", B::Discard}, {"cancel", B::Cancel}};
    const auto id = str(o, "id");
    if (id.isEmpty()) bad("confirm requires a nonempty id");
    QMessageBox::StandardButtons buttons;
    for (auto value : array(o, "buttons")) {
        const auto button = buttonMap.value(value.toString(), B::NoButton);
        if (button == B::NoButton || buttons.testFlag(button)) bad("invalid or duplicate confirm button");
        buttons |= button;
    }
    if (!buttons.testFlag(B::Cancel)) bad("confirm must include cancel");
    const auto defaultButton = buttonMap.value(str(o, "default", "cancel"), B::NoButton);
    if (defaultButton == B::NoButton || !buttons.testFlag(defaultButton)) bad("invalid confirm default");
    const auto title = str(o, "title", "Confirm");
    const auto text = str(o, "text");
    auto *box = new QMessageBox(QMessageBox::Question, title, text, buttons, this);
    box->setTextFormat(Qt::PlainText);
    box->setDefaultButton(defaultButton);
    box->setEscapeButton(B::Cancel);
    box->setWindowModality(Qt::WindowModal);
    box->setAttribute(Qt::WA_DeleteOnClose);
    dialogOpen = true;
    connect(box, &QMessageBox::finished, this, [this, box, id] {
        const auto clicked = box->standardButton(box->clickedButton());
        const auto choice = clicked == B::Save ? QStringLiteral("save")
            : clicked == B::Discard ? QStringLiteral("discard") : QStringLiteral("cancel");
        // Apply the Ject reply after the modal's close handler has returned.
        QTimer::singleShot(0, this, [this, id, choice] {
            dialogOpen = false;
            if (isVisible()) sendEvent(id, "confirm", choice);
        });
    });
    box->open();
}

void Host::fileDialog(const QJsonObject &o)
{
    if (dialogOpen) bad("a dialog is already open");
    const auto id = str(o, "id");
    const auto mode = str(o, "mode");
    if (id.trimmed().isEmpty()) bad("file-dialog requires a nonempty id");
    if (mode != "open" && mode != "save") bad("file-dialog mode must be open or save");
    const bool save = mode == "save";
    const auto title = str(o, "title", save ? "Save file" : "Open file");
    const auto filter = str(o, "filter", "All files (*)");
    const auto path = str(o, "path");
    const auto suffix = str(o, "suffix");
    if (path.contains(QChar::Null) || filter.contains(QChar::Null) ||
        suffix.contains(QChar::Null) || suffix.contains('/') || suffix.contains('\\') || suffix.startsWith('.'))
        bad("invalid file-dialog path, filter, or extension");
    if (!save && !suffix.isEmpty()) bad("file-dialog suffix is available for save only");

    auto *box = new QFileDialog(this, title);
    box->setAcceptMode(save ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
    box->setFileMode(save ? QFileDialog::AnyFile : QFileDialog::ExistingFile);
    box->setSupportedSchemes({QStringLiteral("file")});
    box->setNameFilter(filter);
    if (!suffix.isEmpty()) box->setDefaultSuffix(suffix);
    if (!path.isEmpty()) {
        const QFileInfo initial(path);
        if (initial.isDir()) box->setDirectory(initial.absoluteFilePath());
        else {
            box->setDirectory(initial.absolutePath());
            box->selectFile(initial.fileName());
        }
    }
    box->setWindowModality(Qt::WindowModal);
    box->setAttribute(Qt::WA_DeleteOnClose);
    dialogOpen = true;
    connect(box, &QFileDialog::finished, this, [this, box, id](int result) {
        const auto files = box->selectedUrls();
        const bool ok = result == QDialog::Accepted && files.size() == 1 && files.first().isLocalFile();
        const auto selection = ok ? QFileInfo(files.first().toLocalFile()).absoluteFilePath() : QStringLiteral("");
        QTimer::singleShot(0, this, [this, id, selection, ok] {
            dialogOpen = false;
            if (isVisible()) sendEvent(id, "file-dialog", selection, ok);
        });
    });
    box->open();
}

void Host::apply(const QJsonArray &patches)
{
    for (auto item : patches) {
        auto o = object(item);
        if (o["action"].toString() == "close") {
            forceClose = true;
            close();
            forceClose = false;
            queue.clear();
            return;
        }
        if (o["action"].toString() == "file-dialog") {
            fileDialog(o);
            continue;
        }
        if (o["action"].toString() == "confirm") {
            confirm(o);
            continue;
        }
        if (o["action"].toString() == "capture") {
            const auto path = str(o, "path");
            if (path.isEmpty() || !grab().save(path, "PNG"))
                bad("could not write Qt window screenshot");
            continue;
        }
        if (o.contains("action_id")) {
            auto *action = menuActions.value(str(o, "action_id"));
            if (!action) bad("unknown menu action " + str(o, "action_id"));
            if (o.contains("enabled")) action->setEnabled(boolean(o, "enabled"));
            if (o.contains("text")) action->setText(str(o, "text"));
            continue;
        }
        QWidget *w = widget(str(o, "id"));
        if (!w) bad("unknown patch widget " + str(o, "id"));
        patch(w, o);
    }
}

QWidget *Host::build(const QJsonObject &node, int depth)
{
    if (depth > 48) bad("layout is nested too deeply");
    const auto kind = str(node, "type");
    const auto id = str(node, "id");
    if (kind == "column" || kind == "row" || kind == "splitter") {
        auto box = kind == "splitter" ? static_cast<QWidget*>(new QSplitter(this)) : new QWidget(this);
        box->setObjectName(id);
        QBoxLayout *layout = nullptr;
        if (kind == "column") layout = new QVBoxLayout(box);
        if (kind == "row") layout = new QHBoxLayout(box);
        for (auto item : array(node, "children")) {
            const auto child = object(item);
            const auto weight = integer(child, "stretch", 0, 0, 1000);
            auto w = build(child, depth + 1);
            if (layout) layout->addWidget(w, weight);
            else {
                auto splitter = static_cast<QSplitter*>(box);
                splitter->addWidget(w);
                splitter->setStretchFactor(splitter->count()-1, weight);
            }
        }
        return box;
    }
    if (id.isEmpty() || widgets.contains(id)) bad("invalid or duplicate widget id: " + id);
    QWidget *w = nullptr;
    if (kind == "label") {
        auto label = new QLabel(this);
        label->setTextFormat(Qt::PlainText);
        if (node.contains("accessible_name")) label->setAccessibleName(str(node, "accessible_name"));
        w = label;
    } else if (kind == "button") w = new QPushButton(this);
    else if (kind == "input") w = new QLineEdit(this);
    else if (kind == "editor") w = new QPlainTextEdit(this);
    else if (kind == "checkbox") w = new QCheckBox(this);
    else if (kind == "listbox") w = new QListWidget(this);
    else if (kind == "preview") {
        auto preview = new Preview;
        preview->setParent(this);
        preview->setOpenLinks(false);
        preview->setOpenExternalLinks(false);
        w = preview;
    } else bad("unknown widget type: " + kind);
    w->setObjectName(id);
    widgets.insert(id, w);
    patch(w, node);
    if (auto b = qobject_cast<QPushButton*>(w))
        connect(b, &QPushButton::clicked, this, [this,id] { sendEvent(id, "click"); });
    else if (auto i = qobject_cast<QLineEdit*>(w))
        connect(i, &QLineEdit::textEdited, this, [this,id] { sendEvent(id, "change"); });
    else if (auto e = qobject_cast<QPlainTextEdit*>(w))
        connect(e, &QPlainTextEdit::textChanged, this, [this,id] { sendEvent(id, "change"); });
    else if (auto c = qobject_cast<QCheckBox*>(w))
        connect(c, &QCheckBox::toggled, this, [this,id] { sendEvent(id, "change"); });
    else if (auto l = qobject_cast<QListWidget*>(w)) {
        connect(l, &QListWidget::currentRowChanged, this, [this,id] { sendEvent(id, "select"); });
        if (node.contains("activate") && boolean(node, "activate")) {
            connect(l, &QListWidget::itemActivated, this, [this,id,l](QListWidgetItem *item) {
                if (item && l->row(item) == l->currentRow()) sendEvent(id, "activate");
            });
        }
    }
    return w;
}

void Host::patch(QWidget *w, const QJsonObject &o)
{
    const QSignalBlocker blocker(w);
    if (o.contains("text")) {
        const auto text = str(o, "text");
        if (auto label = qobject_cast<QLabel*>(w)) {
            label->setText(text);
            if (!label->accessibleName().isEmpty()) label->setAccessibleDescription(text);
        }
        else if (auto button = qobject_cast<QAbstractButton*>(w)) button->setText(text);
        else if (auto input = qobject_cast<QLineEdit*>(w)) input->setText(text);
        else if (auto editor = qobject_cast<QPlainTextEdit*>(w)) editor->setPlainText(text);
    }
    if (auto i = qobject_cast<QLineEdit*>(w); i && o.contains("placeholder"))
        i->setPlaceholderText(str(o, "placeholder"));
    if (o.contains("line")) {
        auto *editor = qobject_cast<QPlainTextEdit*>(w);
        if (!editor) bad("line patch requires a plain text editor");
        const auto line = integer(o, "line", 1, 1, editor->document()->blockCount());
        editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(line - 1)));
        editor->centerCursor();
    }
    if (o.contains("visible")) w->setVisible(boolean(o, "visible"));
    if (o.contains("enabled")) w->setEnabled(boolean(o, "enabled"));
    if (o.contains("focus")) {
        if (boolean(o, "focus")) w->setFocus(Qt::OtherFocusReason);
        else w->clearFocus();
    }
    if (auto c = qobject_cast<QCheckBox*>(w); c && o.contains("checked"))
        c->setChecked(boolean(o, "checked"));
    if (auto l = qobject_cast<QListWidget*>(w)) {
        if (o.contains("items")) {
            QStringList items;
            for (auto v : array(o, "items")) {
                if (!v.isString()) bad("list items must be strings");
                items.append(v.toString());
            }
            l->clear();
            l->addItems(items);
        }
        if (o.contains("selected")) l->setCurrentRow(integer(o, "selected", -1, -1, l->count()-1));
    }
    if (auto p = qobject_cast<QTextBrowser*>(w); p && o.contains("markdown"))
        p->document()->setMarkdown(str(o, "markdown"), QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
}

void Host::sendEvent(const QString &id, const QString &kind, const QString &choice, bool accepted)
{
    if (failed) return;
    QJsonObject values;
    for (auto iter = widgets.cbegin(); iter != widgets.cend(); ++iter) {
        QWidget *w = iter.value();
        if (auto i = qobject_cast<QLineEdit*>(w)) values.insert(iter.key(), i->text());
        else if (auto e = qobject_cast<QPlainTextEdit*>(w)) values.insert(iter.key(), e->toPlainText());
        else if (auto c = qobject_cast<QCheckBox*>(w)) values.insert(iter.key(), c->isChecked());
        else if (auto l = qobject_cast<QListWidget*>(w)) values.insert(iter.key(), l->currentRow());
    }
    const auto value = values.value(id);
    QJsonObject event {{ "id", id }, {"kind", kind}, {"values", values},
                       {"text", choice.isNull() ? value.toString(QStringLiteral("")) : choice}, {"index", value.toInt(-1)}, {"checked", value.toBool()}};
    if (kind == "file-dialog") event.insert("accepted", accepted);
    if (!queue.isEmpty() && kind == "change" && queue.back()["kind"] == kind && queue.back()["id"] == id)
        queue.back() = event;
    else
        queue.enqueue(event);
    if (queue.size() > 128) { fail("application is too slow to process events"); return; }
    dispatch();
}

void Host::dispatch()
{
    if (pending || queue.isEmpty() || failed) return;
    pending = true;
    try {
        while (!queue.isEmpty()) apply(callback(queue.dequeue()));
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
    pending = false;
}
