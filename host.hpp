#pragma once
#include <QMainWindow>
#include <QTextBrowser>
#include <QProcess>
#include <QTimer>
#include <QQueue>
#include <QJsonObject>
#include <QHash>
#include <stdexcept>

class Preview final : public QTextBrowser {
    QVariant loadResource(int, const QUrl&) override { return {}; }
};

class Host final : public QMainWindow {
public:
    Host(const QString &program, const QStringList &args);
    ~Host() override { shutdown(); }
    void shutdown();
    QWidget *widget(const QString &id) const { return widgets.value(id); }
    bool isBuilt() const { return built; }
    bool isPending() const { return pending; }
private:
    static constexpr qsizetype MaxFrame = 4'000'000;
    QProcess process;
    QTimer timer;
    QByteArray buffer;
    QHash<QString,QWidget*> widgets;
    QQueue<QJsonObject> queue;
    bool closing = false, built = false, pending = false, failed = false;
    void fail(const QString &reason);
    void receive();
    void message(const QJsonObject &msg);
    QWidget *build(const QJsonObject &node, int depth);
    void patch(QWidget *w, const QJsonObject &obj);
    void sendEvent(const QString &name, const QString &kind);
    void dispatch();
};
