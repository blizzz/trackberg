# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(statstest statstest.cpp)
target_link_libraries(statstest PRIVATE trackbergcore Qt6::Test)
add_test(NAME statstest COMMAND statstest)

add_executable(markdowntest markdowntest.cpp)
target_link_libraries(markdowntest PRIVATE trackbergcore Qt6::Test)
add_test(NAME markdowntest COMMAND markdowntest)

add_executable(inboxtest inboxtest.cpp)
target_link_libraries(inboxtest PRIVATE trackbergcore Qt6::Test)
add_test(NAME inboxtest COMMAND inboxtest)

add_executable(claudetest claudetest.cpp)
target_link_libraries(claudetest PRIVATE trackbergcore Qt6::Test)
add_test(NAME claudetest COMMAND claudetest)

add_executable(synctest synctest.cpp)
target_link_libraries(synctest PRIVATE trackbergcore Qt6::Test)
add_test(NAME synctest COMMAND synctest)

add_executable(implementtest implementtest.cpp)
target_link_libraries(implementtest PRIVATE trackbergcore Qt6::Test)
add_test(NAME implementtest COMMAND implementtest)

add_executable(databasetest databasetest.cpp)
target_link_libraries(databasetest PRIVATE trackbergcore Qt6::Test)
add_test(NAME databasetest COMMAND databasetest)

add_executable(forgejotest forgejotest.cpp)
target_link_libraries(forgejotest PRIVATE trackbergcore Qt6::Test)
add_test(NAME forgejotest COMMAND forgejotest)
