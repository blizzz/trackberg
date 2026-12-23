# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(trackberg VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(ECM 6.0 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMQmlModule)

find_package(Qt6 6.6 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Network Sql)
if(NOT ANDROID)
    find_package(Qt6 6.6 REQUIRED COMPONENTS Widgets Test)
    find_package(KF6 6.8 REQUIRED COMPONENTS DBusAddons WindowSystem Notifications)
endif()
find_package(KF6 6.8 REQUIRED COMPONENTS Kirigami I18n QuickCharts)
find_package(KF6KirigamiAddons 1.0 REQUIRED)
find_package(QCoro6 REQUIRED COMPONENTS Core Network)
find_package(Qt6Keychain REQUIRED)

qcoro_enable_coroutines()

add_subdirectory(src)
if(BUILD_TESTING AND NOT ANDROID)
    add_subdirectory(autotests)
endif()
