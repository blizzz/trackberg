# SPDX-License-Identifier: GPL-3.0-or-later
add_library(trackbergcore STATIC database.cpp stats.cpp markdown.cpp inbox.cpp claudecore.cpp)
target_link_libraries(trackbergcore PUBLIC Qt6::Core Qt6::Sql)
target_include_directories(trackbergcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(trackberg main.cpp githubclient.cpp syncer.cpp configmodels.cpp statsmodel.cpp itemlistmodel.cpp markdowntools.cpp notificationclient.cpp notifier.cpp inboxmodel.cpp claudeclient.cpp clipboard.h)

qt_add_qml_module(trackberg
    URI org.kde.trackberg
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/DashboardPage.qml
        qml/ChartCard.qml
        qml/SettingsPage.qml
        qml/BucketPage.qml
        qml/ViewPage.qml
        qml/ItemListPage.qml
        qml/ItemDetailPage.qml
        qml/AuthorPage.qml
        qml/StateBadge.qml
        qml/CategoryBadge.qml
        qml/PeoplePage.qml
        qml/RangeBar.qml
        qml/Nav.js
        qml/LabelChip.qml
        qml/InboxView.qml
        qml/InboxFilterPage.qml
        qml/CountLabel.qml
)

target_link_libraries(trackberg PRIVATE
    trackbergcore
    Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network
    KF6::I18n KF6::I18nQml
    QCoro6::Core QCoro6::Network
    qt6keychain
)

add_executable(trackberg-claude claudeservice.cpp)
target_link_libraries(trackberg-claude PRIVATE trackbergcore)
target_compile_definitions(trackberg-claude PRIVATE TRACKBERG_VERSION="${PROJECT_VERSION}")
configure_file(trackberg-claude@.service.in ${CMAKE_CURRENT_BINARY_DIR}/trackberg-claude@.service @ONLY)

install(TARGETS trackberg trackberg-claude ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES trackberg-claude.socket ${CMAKE_CURRENT_BINARY_DIR}/trackberg-claude@.service DESTINATION ${KDE_INSTALL_SYSTEMDUSERUNITDIR})
install(PROGRAMS org.kde.trackberg.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES org.kde.trackberg.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
