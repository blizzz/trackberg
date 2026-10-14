// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QStandardPaths>

namespace
{
// the mouse back button does what Alt+Left does; filtered on the window because pages and lists take the press otherwise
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
        if (static_cast<QMouseEvent *>(event)->button() != Qt::BackButton) {
            return false;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            QMetaObject::invokeMethod(watched->property("pageStack").value<QObject *>(), "goBack", Q_ARG(QVariant, QVariant()));
        }
        return true;
    }
};
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("trackberg"));
    QApplication::setApplicationDisplayName(QStringLiteral("Trackberg"));
    QApplication::setOrganizationName(QStringLiteral("trackberg"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QApplication::setDesktopFileName(QStringLiteral("org.kde.trackberg"));
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("org.kde.trackberg")));
    KLocalizedString::setApplicationDomain("trackberg");

    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    }

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/trackberg");
    QDir().mkpath(dataDir);
    if (!Database::open(dataDir + QStringLiteral("/trackberg.sqlite"))) {
        return 1;
    }

    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.loadFromModule("org.kde.trackberg", "Main");
    if (engine.rootObjects().isEmpty()) {
        return 1;
    }
    engine.rootObjects().first()->installEventFilter(new BackButtonFilter(&app));
    return app.exec();
}
