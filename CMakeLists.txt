cmake_minimum_required(VERSION 3.21)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt" POLYBOOK_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt")
project(PMArbitrage VERSION ${POLYBOOK_VERSION} LANGUAGES CXX)
if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8> $<$<COMPILE_LANGUAGE:CXX>:/permissive->)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Quick QuickControls2 Network WebSockets Svg)
add_library(marketdata STATIC
    holdings.cpp holdings.h spreadscanner.cpp spreadscanner.h windowbooks.cpp windowbooks.h
    tradehistory.cpp tradehistory.h
    pricehistory.cpp pricehistory.h pairanalytics.cpp pairanalytics.h
    applanguage.cpp applanguage.h
    marketresolver.cpp marketresolver.h
    orderbook.cpp orderbook.h
    session.cpp session.h trading.cpp trading.h)
target_compile_definitions(marketdata PUBLIC POLYBOOK_VERSION="${PROJECT_VERSION}")
target_include_directories(marketdata PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(marketdata PUBLIC Qt6::Core Qt6::Network Qt6::WebSockets PRIVATE Qt6::Gui)

function(add_pmarbitrage_ui target)
    target_link_libraries(${target} PRIVATE marketdata Qt6::Quick Qt6::QuickControls2 Qt6::Svg)
    qt_add_resources(${target} "views" PREFIX "/" FILES
        ui/TradeLedger.qml ui/CurrentOrders.qml ui/MarketPane.qml ui/PairPanel.qml ui/Segments.qml ui/SpreadChart.qml
        ui/Main.qml ui/SpreadScanner.qml ui/ActionButton.qml ui/Glyph.qml ui/StartPanel.qml ui/Book.qml ui/TradeTape.qml
        ui/DepthChart.qml ui/MovablePopup.qml ui/TradePanel.qml ui/OrdersPanel.qml ui/OrderValue.qml signer.py setup-trading.sh
        ui/DepthSide.qml ui/MarketPicker.qml ui/OutcomeStyle.js ui/LanguageChoice.qml ui/en.json ui/zh-CN.json ui/icon.png)
endfunction()

qt_add_executable(pmarbitrage main.cpp)
add_pmarbitrage_ui(pmarbitrage)
if(WIN32)
    enable_language(RC)
    set_target_properties(pmarbitrage PROPERTIES WIN32_EXECUTABLE TRUE)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/pmarbitrage.rc"
        "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/packaging/icon.ico\"\n")
    target_sources(pmarbitrage PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/pmarbitrage.rc")
elseif(APPLE)
    set_target_properties(pmarbitrage PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "PMArbitrage"
        MACOSX_BUNDLE_GUI_IDENTIFIER "app.pmarbitrage.desktop"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "icon.icns")
    set_source_files_properties(packaging/icon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(pmarbitrage PRIVATE packaging/icon.icns)
endif()
install(TARGETS pmarbitrage BUNDLE DESTINATION . RUNTIME DESTINATION bin)

include(CTest)
if(BUILD_TESTING AND NOT WIN32 AND NOT APPLE)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
    find_package(Python3 3.11 COMPONENTS Interpreter REQUIRED)
    add_test(NAME signer COMMAND ${Python3_EXECUTABLE} -I -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/signer_test.py)
    qt_add_executable(marketresolver_test tests/marketresolver_test.cpp)
    target_link_libraries(marketresolver_test PRIVATE marketdata Qt6::Test)
    add_test(NAME markets COMMAND marketresolver_test)
    foreach(component IN ITEMS tape pricehistory tradehistory trading_pair pairanalytics holdings spreadscanner)
        qt_add_executable(${component}_test tests/${component}_test.cpp)
        target_link_libraries(${component}_test PRIVATE marketdata Qt6::Test)
        add_test(NAME ${component} COMMAND ${component}_test)
    endforeach()
    qt_add_executable(book_test tests/book_test.cpp)
    add_pmarbitrage_ui(book_test)
    target_link_libraries(book_test PRIVATE Qt6::Test)
    add_test(NAME orderbook COMMAND book_test)
    add_test(NAME startup COMMAND pmarbitrage --self-test)
    set_tests_properties(orderbook startup PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QML_DISABLE_DISK_CACHE=1")
endif()
