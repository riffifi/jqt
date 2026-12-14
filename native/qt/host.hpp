#pragma once
#include <QMainWindow>
#include <QAction>
#include <QTextBrowser>
#include <QQueue>
#include <QJsonObject>
#include <QHash>
#include <stdexcept>
#include <functional>
#include <QJsonArray>

class Preview final : public QTextBrowser {
    QVariant loadResource(int, const QUrl&) override { return {}; }
};

class Host final : public QMainWindow {
public:
    using Callback = std::function<QJsonArray(const QJsonObject&)>;
    explicit Host(Callback callback);
    void start(const QJsonObject &spec);
    QString error() const { return failure; }
    QWidget *widget(const QString &id) const { return widgets.value(id); }
    bool isBuilt() const { return built; }
    bool isPending() const { return pending; }
protected:
    void closeEvent(QCloseEvent *event) override;
private:
    Callback callback;
    QString failure;
    QHash<QString,QWidget*> widgets;
    QHash<QString,QAction*> menuActions;
    QQueue<QJsonObject> queue;
    bool built = false, pending = false, failed = false;
    bool confirmClose = false, closeQueued = false, forceClose = false, dialogOpen = false;
    void buildStatusBar(const QJsonObject &spec);
    void buildMenus(const QJsonArray &menus);
    void fileDialog(const QJsonObject &obj);
    void confirm(const QJsonObject &obj);
    void apply(const QJsonArray &patches);
    void fail(const QString &reason);
    QWidget *build(const QJsonObject &node, int depth);
    void patch(QWidget *w, const QJsonObject &obj);
    void sendEvent(const QString &name, const QString &kind, const QString &choice = {}, bool accepted = false);
    void dispatch();
};
