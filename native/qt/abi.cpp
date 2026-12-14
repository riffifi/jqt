#include "host.hpp"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <map>
#include <memory>
#include <mutex>
#include <QJsonDocument>
#include <QStyleFactory>
#include <QThread>
#ifdef __linux__
#include <unistd.h>
#include <sys/stat.h>
#include <cerrno>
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

// These locks outlive the GUI, including cleanup in Ject after qt.run returns.
extern "C" int jqt_lock_workspace(const char *data, size_t len,
                                 SaveError output, SaveError save_error, void *ctx) noexcept
{
    try {
        const auto path = QString::fromUtf8(data, qsizetype(len));
        const QFileInfo original(path);
        if (path.isEmpty() || path.contains(QChar(u'\0')) || path.endsWith(u'/') ||
            original.fileName() == "." || original.fileName() == "..")
            throw std::runtime_error("expected a workspace file path");
        QString canonical;
        if (original.exists()) {
            if (!original.isFile()) throw std::runtime_error("workspace must be a regular file");
            canonical = original.canonicalFilePath();
        } else {
            if (original.isSymLink()) throw std::runtime_error("workspace is a dangling symlink");
            const auto directory = QFileInfo(original.path()).canonicalFilePath();
            if (directory.isEmpty() || !QFileInfo(directory).isDir())
                throw std::runtime_error("workspace parent must be an existing directory");
            canonical = QDir(directory).filePath(original.fileName());
        }
        if (canonical.isEmpty()) throw std::runtime_error("cannot resolve workspace path");
        const auto suffix = QStringLiteral(".jqt-lock");
        if (canonical.endsWith(suffix, Qt::CaseInsensitive) ||
            canonical.endsWith(suffix + ".rmlock", Qt::CaseInsensitive))
            throw std::runtime_error("workspace lock sidecar names are reserved");
#ifdef __linux__
        struct stat info {};
        const auto localPath = QFile::encodeName(canonical);
        const int status = stat(localPath.constData(), &info);
        if (status != 0 && (errno != ENOENT || original.exists()))
            throw std::runtime_error("cannot inspect workspace file");
        if (status == 0 &&
            (!S_ISREG(info.st_mode) || info.st_nlink != 1))
            throw std::runtime_error("workspace must be a regular file without hard-link aliases");
#endif
        static std::mutex guard;
        static std::map<QString, std::unique_ptr<QLockFile>> locks;
        const std::lock_guard<std::mutex> synchronized(guard);
        if (locks.find(canonical) == locks.end()) {
            const auto hash = QCryptographicHash::hash(QFileInfo(canonical).fileName().toUtf8(), QCryptographicHash::Sha256).toHex();
            const auto sidecar = QDir(QFileInfo(canonical).absolutePath()).filePath("." + QString::fromLatin1(hash) + suffix);
            const QFileInfo lockInfo(sidecar);
            if (lockInfo.isSymLink() || (lockInfo.exists() && !lockInfo.isFile()))
                throw std::runtime_error("workspace lock path is not a regular file");
            auto lock = std::make_unique<QLockFile>(sidecar);
            lock->setStaleLockTime(0);
            if (!lock->tryLock(0)) {
                if (lock->error() == QLockFile::LockFailedError)
                    throw std::runtime_error("workspace is already open (or has an inaccessible lock)");
                throw std::runtime_error("cannot create the workspace lock; check directory permissions");
            }
            locks.emplace(canonical, std::move(lock));
        }
        const auto bytes = canonical.toUtf8();
        output(ctx, bytes.constData(), size_t(bytes.size()));
        return 0;
    } catch (const std::exception &error) {
        const QByteArray bytes(error.what());
        save_error(ctx, bytes.constData(), size_t(bytes.size()));
    } catch (...) {
        constexpr char error[] = "unexpected Qt lock error";
        save_error(ctx, error, sizeof(error) - 1);
    }
    return 1;
}
