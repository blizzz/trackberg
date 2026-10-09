# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(statstest statstest.cpp)
target_link_libraries(statstest PRIVATE trackbergcore Qt6::Test)
add_test(NAME statstest COMMAND statstest)
