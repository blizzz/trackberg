# SPDX-License-Identifier: GPL-3.0-or-later
add_library(trackbergcore STATIC database.cpp stats.cpp markdown.cpp inbox.cpp claudecore.cpp implement.cpp sync.cpp forgejo.cpp)
target_link_libraries(trackbergcore PUBLIC Qt6::Core Qt6::Sql PRIVATE md4c::md4c-html)
target_include_directories(trackbergcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

set(trackberg_SRCS main.cpp githubclient.cpp forgejoclient.cpp syncer.cpp configmodels.cpp statsmodel.cpp itemlistmodel.cpp markdowntools.cpp notificationclient.cpp notifier.cpp inboxmodel.cpp searchmodel.cpp claudeclient.cpp clipboard.h)
if(ANDROID)
    qt_add_executable(trackberg ${trackberg_SRCS})
else()
    add_executable(trackberg ${trackberg_SRCS})
endif()

target_compile_definitions(trackberg PRIVATE TRACKBERG_VERSION="${PROJECT_VERSION}")

qt_add_qml_module(trackberg
    URI org.kde.trackberg
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/DashboardPage.qml
        qml/ChartCard.qml
        qml/SettingsPage.qml
        qml/SettingsListPage.qml
        qml/AccountsPage.qml
        qml/ClaudePage.qml
        qml/ClaudePromptPage.qml
        qml/ClaudeStagePage.qml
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
        qml/ThreadInfo.qml
        qml/SearchPage.qml
        qml/InboxFilterPage.qml
        qml/CountLabel.qml
        qml/PullToRefresh.qml
        qml/Card.qml
        qml/LinkLabel.qml
        qml/HostBadge.qml
        qml/Login.js
    RESOURCES
        logos/codeberg-blue.svg
        logos/codeberg-white.svg
        logos/forgejo.svg
)

target_link_libraries(trackberg PRIVATE
    trackbergcore
    Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network
    KF6::I18n KF6::I18nQml
    QCoro6::Core QCoro6::Network
    qt6keychain
)

if(ANDROID)
    set_target_properties(trackberg PROPERTIES PREFIX "lib")
    include(ECMAddAndroidApk)
    ecm_add_android_apk(trackberg ANDROID_DIR ${CMAKE_SOURCE_DIR}/android)
    kirigami_package_breeze_icons(ICONS
        checkmark dialog-cancel dialog-error dialog-ok arrow-down dialog-password dialog-warning document-edit document-save document-send documentinfo
        edit-clear-all edit-copy edit-delete edit-undo edit-none edit-select-all edit-select-none folder folder-git
        internet-services list-add list-remove mail-mark-read mail-unread notifications notifications-disabled
        overflow-menu settings-configure system-search system-users tools-wizard view-filter view-refresh view-visible
    )
    install(TARGETS trackberg ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
    return()
endif()

target_link_libraries(trackberg PRIVATE Qt6::Widgets KF6::DBusAddons KF6::WindowSystem KF6::Notifications)

add_executable(trackberg-claude claudeservice.cpp)
target_link_libraries(trackberg-claude PRIVATE trackbergcore)
target_compile_definitions(trackberg-claude PRIVATE TRACKBERG_VERSION="${PROJECT_VERSION}")
configure_file(trackberg-claude@.service.in ${CMAKE_CURRENT_BINARY_DIR}/trackberg-claude@.service @ONLY)
configure_file(trackberg-claude-implement.service.in ${CMAKE_CURRENT_BINARY_DIR}/trackberg-claude-implement.service @ONLY)

install(TARGETS trackberg trackberg-claude ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES trackberg-claude.socket ${CMAKE_CURRENT_BINARY_DIR}/trackberg-claude@.service trackberg-claude-implement.timer
              ${CMAKE_CURRENT_BINARY_DIR}/trackberg-claude-implement.service DESTINATION ${KDE_INSTALL_SYSTEMDUSERUNITDIR})
install(PROGRAMS org.kde.trackberg.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES trackberg.notifyrc DESTINATION ${KDE_INSTALL_KNOTIFYRCDIR})
install(FILES org.kde.trackberg.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
