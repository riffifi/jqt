#include "host.hpp"
#include <QApplication>
#include <QJsonDocument>
#include <QStyleFactory>
#include <QThread>
#ifdef __linux__
#include <unistd.h>
#include <sys/syscall.h>
#endif

// The returned callback bytes belong to Rust. They remain valid until the next
// callback or until this synchronous Run call unwinds.
using Callback = int (*)(void *, const char *, size_t, const char **, size_t *);
using SaveError = void (*)(void *, const char *, size_t);

extern "C" int jqt_run(const char *spec, size_t spec_len,
                       const char *style, size_t style_len,
                       Callback callback, SaveError save_error, void *ctx) noexcept
{
    try {
#ifdef __linux__
        if (syscall(SYS_gettid) != getpid())
            throw std::runtime_error("Qt must be launched from the process main thread");
#endif
        if (QCoreApplication::instance())
            throw std::runtime_error("Qt is already running in this process");
        auto doc = QJsonDocument::fromJson(QByteArray(spec, qsizetype(spec_len)));
        if (!doc.isObject()) throw std::runtime_error("expected a window specification object");
        int argc = 1;
        char app_name[] = "ject";
        char *argv[] = { app_name, nullptr };
        QApplication app(argc, argv);
        if (style_len) {
            app.setStyle("Fusion");
            app.setStyleSheet(QString::fromUtf8(style, qsizetype(style_len)));
        }
        Host host([&](const QJsonObject &event) {
            auto packet = QJsonDocument(event).toJson(QJsonDocument::Compact);
            const char *out = nullptr;
            size_t len = 0;
            if (callback(ctx, packet.constData(), size_t(packet.size()), &out, &len) != 0)
                throw std::runtime_error("Ject event callback failed");
            auto result = QJsonDocument::fromJson(QByteArray(out, qsizetype(len)));
            if (!result.isArray()) throw std::runtime_error("event callback must return nil or a patch array");
            return result.array();
        });
        host.start(doc.object());
        app.exec();
        if (!host.error().isEmpty()) throw std::runtime_error(host.error().toUtf8().constData());
        return 0;
    } catch (const std::exception &e) {
        const QByteArray error(e.what());
        save_error(ctx, error.constData(), size_t(error.size()));
    } catch (...) {
        constexpr char error[] = "unexpected Qt native exception";
        save_error(ctx, error, sizeof(error) - 1);
    }
    return 1;
}
