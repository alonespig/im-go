cmake_minimum_required(VERSION 3.21)

project(GoIMClient VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Svg Network WebSockets Sql Concurrent)
qt_standard_project_setup(REQUIRES 6.8)
# 客户端全部界面均由 C++ 构建，没有 .ui 文件；当前 MSYS2 的 uic 无法启动，因此禁用未使用的 UIC 探测。
set(CMAKE_AUTOUIC OFF)
find_package(Qt6 6.8 QUIET COMPONENTS Test)

add_library(goim_theme OBJECT src/ui/Theme.h src/ui/Theme.cpp resources/resources.qrc)
set_target_properties(goim_theme PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
target_include_directories(goim_theme PUBLIC src)
target_link_libraries(goim_theme PUBLIC Qt6::Widgets Qt6::Svg)

set(GOIM_CLIENT_SOURCES
    src/main.cpp
    src/protocol/Types.h
    src/protocol/Protocol.h
    src/protocol/Protocol.cpp
    src/protocol/FileNames.h
    src/protocol/FileNames.cpp
    src/network/ServerAddress.h
    src/network/HttpClient.h
    src/network/HttpClient.cpp
    src/network/WsClient.h
    src/network/WsClient.cpp
    src/managers/SessionManager.h
    src/managers/SessionManager.cpp
    src/managers/AvatarManager.h
    src/managers/AvatarManager.cpp
    src/managers/SyncManager.h
    src/managers/SyncManager.cpp
    src/managers/ThumbnailManager.h
    src/managers/ThumbnailManager.cpp
    src/managers/SoundManager.h
    src/managers/SoundManager.cpp
    src/storage/LocalStore.h
    src/storage/LocalStore.cpp
    src/controllers/AuthController.h
    src/controllers/AuthController.cpp
    src/controllers/ChatController.h
    src/controllers/ChatController.cpp
    src/controllers/SocialController.h
    src/controllers/SocialController.cpp
    src/models/ConversationModel.h
    src/models/ConversationModel.cpp
    src/models/ConversationFilterModel.h
    src/models/ConversationFilterModel.cpp
    src/models/MessageModel.h
    src/models/MessageModel.cpp
    src/ui/MessageDelegate.h
    src/ui/MessageDelegate.cpp
    src/ui/ConversationDelegate.h
    src/ui/ConversationDelegate.cpp
    src/ui/ContactsDialog.h
    src/ui/ContactsDialog.cpp
    src/ui/ImagePreviewDialog.h
    src/ui/ImagePreviewDialog.cpp
    src/ui/GroupDialog.h
    src/ui/GroupDirectory.h
    src/ui/GroupDirectory.cpp
    src/ui/GroupDialog.cpp
    src/ui/LoginWindow.h
    src/ui/LoginWindow.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
    src/ui/SettingsDialog.h
    src/ui/SettingsDialog.cpp
)

qt_add_executable(goim_client WIN32 ${GOIM_CLIENT_SOURCES})
set_target_properties(goim_client PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
target_include_directories(goim_client PRIVATE src)
target_link_libraries(goim_client PRIVATE
    goim_theme
    Qt6::Widgets
    Qt6::Network
    Qt6::WebSockets
    Qt6::Sql
    Qt6::Concurrent
)
if (WIN32)
    configure_file(resources/im-go.rc.in im-go.rc @ONLY)
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/im-go.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/im-go.ico")
    if (MINGW AND CMAKE_RC_COMPILER MATCHES " " AND CMAKE_RC_COMPILER MATCHES "windres")
        # windres 自动拼接的预处理器路径遇到空格会被截断，改从工具链 PATH 查找。
        set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/im-go.rc" APPEND PROPERTY
            COMPILE_OPTIONS --preprocessor=cpp --preprocessor-arg=-DRC_INVOKED)
    endif()
    target_sources(goim_client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/im-go.rc")
    target_link_libraries(goim_client PRIVATE winmm)
    set_target_properties(goim_client PROPERTIES WIN32_EXECUTABLE TRUE OUTPUT_NAME "IM-Go")
endif()

if (TARGET Qt6::Test)
    enable_testing()
    qt_add_executable(goim_client_registration_tests
        tests/tst_registration.cpp
        src/protocol/Protocol.cpp
        src/network/HttpClient.cpp
        src/controllers/AuthController.cpp
        src/managers/SessionManager.cpp
        src/ui/LoginWindow.cpp
    )
    set_target_properties(goim_client_registration_tests PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
    target_include_directories(goim_client_registration_tests PRIVATE src)
    target_link_libraries(goim_client_registration_tests PRIVATE Qt6::Test goim_theme Qt6::Network)
    add_test(NAME goim_client_registration_tests COMMAND goim_client_registration_tests)

    qt_add_executable(goim_client_tests
        tests/tst_protocol.cpp
        src/protocol/FileNames.h
        src/protocol/FileNames.cpp
        src/protocol/Protocol.h
        src/protocol/Protocol.cpp
    )
    set_target_properties(goim_client_tests PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
    target_include_directories(goim_client_tests PRIVATE src)
    target_link_libraries(goim_client_tests PRIVATE Qt6::Test Qt6::Core)
    add_test(NAME goim_client_tests COMMAND goim_client_tests)

    qt_add_executable(goim_client_model_tests
        tests/tst_models.cpp
        src/protocol/Protocol.h
        src/protocol/Protocol.cpp
        src/protocol/Types.h
        src/models/ConversationModel.h
        src/models/ConversationModel.cpp
        src/models/ConversationFilterModel.h
        src/models/ConversationFilterModel.cpp
        src/models/MessageModel.h
        src/models/MessageModel.cpp
    )
    set_target_properties(goim_client_model_tests PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
    target_include_directories(goim_client_model_tests PRIVATE src)
    target_link_libraries(goim_client_model_tests PRIVATE Qt6::Test Qt6::Core)
    add_test(NAME goim_client_model_tests COMMAND goim_client_model_tests)

    qt_add_executable(goim_client_delegate_tests
        tests/tst_delegates.cpp
        src/protocol/Protocol.h
        src/protocol/Protocol.cpp
        src/protocol/Types.h
        src/models/ConversationModel.h
        src/models/ConversationModel.cpp
        src/models/MessageModel.h
        src/models/MessageModel.cpp
        src/ui/ConversationDelegate.h
        src/ui/ConversationDelegate.cpp
        src/ui/MessageDelegate.h
        src/ui/MessageDelegate.cpp
    )
    set_target_properties(goim_client_delegate_tests PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
    target_include_directories(goim_client_delegate_tests PRIVATE src)
    target_link_libraries(goim_client_delegate_tests PRIVATE Qt6::Test goim_theme)
    add_test(NAME goim_client_delegate_tests COMMAND goim_client_delegate_tests)

    qt_add_executable(goim_client_window_tests
        tests/tst_mainwindow.cpp
        src/managers/AvatarManager.cpp
        src/network/HttpClient.cpp
        src/controllers/SocialController.cpp
        src/managers/SessionManager.cpp
        src/ui/ContactsDialog.cpp
        src/ui/GroupDirectory.h
        src/ui/GroupDirectory.cpp
        src/ui/GroupDialog.cpp
        src/protocol/Protocol.h
        src/protocol/Protocol.cpp
        src/protocol/Types.h
        src/models/ConversationFilterModel.h
        src/models/ConversationFilterModel.cpp
        src/models/ConversationModel.h
        src/models/ConversationModel.cpp
        src/models/MessageModel.h
        src/models/MessageModel.cpp
        src/ui/ConversationDelegate.h
        src/ui/ConversationDelegate.cpp
        src/ui/MessageDelegate.h
        src/ui/MessageDelegate.cpp
        src/ui/SettingsDialog.h
        src/ui/SettingsDialog.cpp
        src/ui/MainWindow.h
        src/ui/MainWindow.cpp
    )
    set_target_properties(goim_client_window_tests PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
    target_include_directories(goim_client_window_tests PRIVATE src)
    target_link_libraries(goim_client_window_tests PRIVATE Qt6::Test goim_theme Qt6::Network)
    add_test(NAME goim_client_window_tests COMMAND goim_client_window_tests)

    qt_add_executable(goim_client_thumbnail_tests
        tests/tst_thumbnails.cpp
        src/managers/ThumbnailManager.h
        src/managers/ThumbnailManager.cpp
    )
    set_target_properties(goim_client_thumbnail_tests PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
    target_include_directories(goim_client_thumbnail_tests PRIVATE src)
    target_link_libraries(goim_client_thumbnail_tests PRIVATE Qt6::Test Qt6::Gui Qt6::Concurrent)
    add_test(NAME goim_client_thumbnail_tests COMMAND goim_client_thumbnail_tests)

    qt_add_executable(goim_client_storage_tests
        tests/tst_storage.cpp
        src/protocol/Protocol.h
        src/protocol/Protocol.cpp
        src/protocol/Types.h
        src/storage/LocalStore.h
        src/storage/LocalStore.cpp
    )
    set_target_properties(goim_client_storage_tests PROPERTIES AUTOMOC_COMPILER_PREDEFINES OFF)
    target_include_directories(goim_client_storage_tests PRIVATE src)
    target_link_libraries(goim_client_storage_tests PRIVATE Qt6::Test Qt6::Core Qt6::Sql)
    add_test(NAME goim_client_storage_tests COMMAND goim_client_storage_tests)
endif()
