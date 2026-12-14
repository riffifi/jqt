#include "host.hpp"
#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QPlainTextEdit>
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

Host::Host(const QString &program, const QStringList &args)
{
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, [this] { fail("Ject backend did not reply within 10 seconds"); });
    connect(&process, &QProcess::started, this, [this] { process.write("jqt-1\n"); });
    connect(&process, &QProcess::readyReadStandardOutput, this, [this] { receive(); });
    connect(&process, &QProcess::errorOccurred, this, [this](auto) {
        if (!closing) fail(process.errorString());
    });
    connect(&process, &QProcess::finished, this, [this](int code, auto) {
        receive();
        if (!closing) fail(QString("Ject backend exited unexpectedly (%1)").arg(code));
    });
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    timer.start(10000);
    process.start(program, args);
}

void Host::fail(const QString &reason)
{
    if (failed) return;
    failed = true;
    qCritical().noquote() << "jqt:" << reason;
    QCoreApplication::exit(1);
}

void Host::receive()
{
    if (closing || failed) return;
    buffer += process.readAllStandardOutput();
    try {
        while (true) {
            const auto end = buffer.indexOf('\n');
            if (end < 0) break;
            if (end > MaxFrame) bad("protocol message too large");
            QJsonParseError error;
            auto doc = QJsonDocument::fromJson(buffer.left(end), &error);
            buffer.remove(0, end + 1);
            if (error.error != QJsonParseError::NoError || !doc.isObject())
                bad("invalid JSON from backend: " + error.errorString());
            message(doc.object());
        }
        if (buffer.size() > MaxFrame) bad("protocol message too large");
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
}

void Host::message(const QJsonObject &msg)
{
    const auto type = str(msg, "type");
    if (!built && type == "ui") {
        timer.stop();
        auto spec = object(msg["spec"]);
        setWindowTitle(str(spec, "title", "JQt"));
        resize(integer(spec, "width", 800, 1, 10000), integer(spec, "height", 600, 1, 10000));
        setCentralWidget(build(object(spec["body"]), 0));
        built = true;
        show();
        sendEvent({}, "ready");
    } else if (built && pending && type == "patch") {
        timer.stop();
        for (auto item : array(msg, "patches")) {
            auto o = object(item);
            QWidget *w = widget(str(o, "id"));
            if (!w) bad("unknown patch widget " + str(o, "id"));
            patch(w, o);
        }
        pending = false;
        dispatch();
    } else {
        bad("unexpected backend message");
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
    else if (auto l = qobject_cast<QListWidget*>(w))
        connect(l, &QListWidget::currentRowChanged, this, [this,id] { sendEvent(id, "select"); });
    return w;
}

void Host::patch(QWidget *w, const QJsonObject &o)
{
    const QSignalBlocker blocker(w);
    if (o.contains("text")) {
        const auto text = str(o, "text");
        if (auto label = qobject_cast<QLabel*>(w)) label->setText(text);
        else if (auto button = qobject_cast<QAbstractButton*>(w)) button->setText(text);
        else if (auto input = qobject_cast<QLineEdit*>(w)) input->setText(text);
        else if (auto editor = qobject_cast<QPlainTextEdit*>(w)) editor->setPlainText(text);
    }
    if (auto i = qobject_cast<QLineEdit*>(w); i && o.contains("placeholder"))
        i->setPlaceholderText(str(o, "placeholder"));
    if (o.contains("enabled")) w->setEnabled(boolean(o, "enabled"));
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

void Host::sendEvent(const QString &id, const QString &kind)
{
    if (closing || failed) return;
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
                       {"text", value.toString(QStringLiteral(""))}, {"index", value.toInt(-1)}, {"checked", value.toBool()}};
    if (!queue.isEmpty() && kind == "change" && queue.back()["kind"] == kind && queue.back()["id"] == id)
        queue.back() = event;
    else
        queue.enqueue(event);
    if (queue.size() > 128) { fail("application is too slow to process events"); return; }
    dispatch();
}

void Host::dispatch()
{
    if (pending || queue.isEmpty() || closing || failed) return;
    auto packet = QJsonDocument(queue.dequeue()).toJson(QJsonDocument::Compact);
    if (packet.size() > MaxFrame) { fail("event exceeds transport size limit"); return; }
    pending = true;
    timer.start(10000);
    process.write(packet + '\n');
}

void Host::shutdown()
{
    if (closing) return;
    timer.stop();
    closing = true;
    if (process.state() == QProcess::NotRunning) return;
    process.write("{\"kind\":\"close\"}\n");
    process.closeWriteChannel();
    if (!process.waitForFinished(750)) {
        process.terminate();
        if (!process.waitForFinished(750)) {
            process.kill();
            process.waitForFinished(1000);
        }
    }
}
