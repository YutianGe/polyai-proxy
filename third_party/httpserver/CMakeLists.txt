add_library(httpserver STATIC
    httpglobal.cpp
    httplistener.cpp
    httpconnectionhandler.cpp
    httpconnectionhandlerpool.cpp
    httprequest.cpp
    httpresponse.cpp
    httpcookie.cpp
    httprequesthandler.cpp
    httpsession.cpp
    httpsessionstore.cpp
    staticfilecontroller.cpp
)

target_include_directories(httpserver PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(httpserver PUBLIC Qt${QT_VERSION_MAJOR}::Network)

target_compile_definitions(httpserver PRIVATE
    $<$<CONFIG:Debug>:SUPERVERBOSE>
)
