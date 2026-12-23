// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>
#ifdef Q_OS_ANDROID
#include <QGuiApplication>
using Application = QGuiApplication;
#else
#include <KDBusService>
#include <KWindowSystem>
#include <QApplication>
#include <QMessageBox>
using Application = QApplication;
#endif
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QStandardPaths>

namespace
{
// the mouse back/forward buttons do what Alt+Left/Alt+Right do; filtered per window because pages and lists take the press otherwise
class BackButtonFilter : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonRelease) {
            return false;
        }
        if (!qobject_cast<QQuickWindow *>(watched)) {
            return false;
        }
        const auto button = static_cast<QMouseEvent *>(event)->button();
        if (button != Qt::BackButton && button != Qt::ForwardButton) {
            return false;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            if (button == Qt::BackButton) {
                QMetaObject::invokeMethod(watched->property("pageStack").value<QObject *>(), "goBack", Q_ARG(QVariant, QVariant()));
            } else {
                QMetaObject::invokeMethod(watched, "navigateForward");
            }
        }
        return true;
    }
};
}

int main(int argc, char *argv[])
{
    Application app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("trackberg"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Trackberg"));
    QGuiApplication::setOrganizationName(QStringLiteral("trackberg"));
    QGuiApplication::setApplicationVersion(QStringLiteral(TRACKBERG_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("org.kde.trackberg"));
    QGuiApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("org.kde.trackberg")));
    KLocalizedString::setApplicationDomain("trackberg");

#ifdef Q_OS_ANDROID
    QQuickStyle::setStyle(QStringLiteral("org.kde.breeze"));
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#else
    KDBusService service(KDBusService::Unique | KDBusService::NoExitOnFailure);
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    }
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/trackberg");
#endif
    QDir().mkpath(dataDir);
    // titles of private repositories and Claude results; the Claude feature implies another local account
    QFile::setPermissions(dataDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (!Database::open(dataDir + QStringLiteral("/trackberg.sqlite"))) {
#ifndef Q_OS_ANDROID
        QMessageBox::critical(nullptr, {}, i18n("Trackberg cannot open its database in %1. It may have been written by a newer version of Trackberg.", dataDir));
#endif
        return 1;
    }

    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.loadFromModule("org.kde.trackberg", "Main");
    if (engine.rootObjects().isEmpty()) {
        return 1;
    }
    QObject *root = engine.rootObjects().first();
    app.installEventFilter(new BackButtonFilter(&app));
#ifndef Q_OS_ANDROID
    // any website can open trackberg:// links, so they may only ever switch to the inbox
    const auto handleUrls = [root](const QStringList &args) {
        for (const QString &arg : args) {
            if (arg.startsWith(QLatin1String("trackberg://inbox"), Qt::CaseInsensitive)) {
                QMetaObject::invokeMethod(root, "selectScope", Q_ARG(QVariant, QStringLiteral("inbox")));
                return;
            }
        }
    };
    handleUrls(app.arguments().mid(1));
    QObject::connect(&service, &KDBusService::activateRequested, root, [root, handleUrls](const QStringList &args) {
        handleUrls(args.mid(1));
        if (auto window = qobject_cast<QWindow *>(root)) {
            window->show();
            KWindowSystem::updateStartupId(window);
            KWindowSystem::activateWindow(window);
        }
    });
#endif
    const int ret = app.exec();
    // kept pages have no QObject parent; left to the engine's final GC they are destroyed after their windows and crash
    for (QWindow *window : QGuiApplication::topLevelWindows()) {
        if (window->metaObject()->indexOfMethod("closeLayers()") >= 0) {
            QMetaObject::invokeMethod(window, "closeLayers");
        }
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return ret;
}
