cmake_minimum_required(VERSION 3.21)

project(GoIMClient VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network WebSockets Sql)
find_package(Qt6 QUIET COMPONENTS Test)

set(GOIM_CLIENT_SOURCES
    src/main.cpp
    src/protocol/Types.h
    src/protocol/Protocol.h
    src/protocol/Protocol.cpp
    src/network/HttpClient.h
    src/network/HttpClient.cpp
    src/network/WsClient.h
    src/network/WsClient.cpp
    src/managers/SessionManager.h
    src/managers/SessionManager.cpp
    src/managers/SyncManager.h
    src/managers/SyncManager.cpp
    src/storage/LocalStore.h
    src/storage/LocalStore.cpp
    src/controllers/AuthController.h
    src/controllers/AuthController.cpp
    src/controllers/ChatController.h
    src/controllers/ChatController.cpp
    src/models/ConversationModel.h
    src/models/ConversationModel.cpp
    src/ui/LoginWindow.h
    src/ui/LoginWindow.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
    resources/resources.qrc
)

qt_add_executable(goim_client WIN32 ${GOIM_CLIENT_SOURCES})
target_include_directories(goim_client PRIVATE src)
target_link_libraries(goim_client PRIVATE
    Qt6::Widgets
    Qt6::Network
    Qt6::WebSockets
    Qt6::Sql
)

if (WIN32)
    set_target_properties(goim_client PROPERTIES
        WIN32_EXECUTABLE TRUE
    )
endif()

if (TARGET Qt6::Test)
    enable_testing()
    qt_add_executable(goim_client_tests
        tests/tst_protocol.cpp
        src/protocol/Protocol.h
        src/protocol/Protocol.cpp
    )
    target_include_directories(goim_client_tests PRIVATE src)
    target_link_libraries(goim_client_tests PRIVATE Qt6::Test Qt6::Core)
    add_test(NAME goim_client_tests COMMAND goim_client_tests)
endif()
