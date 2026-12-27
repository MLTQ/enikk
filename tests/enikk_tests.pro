QT += core gui quick quickcontrols2 network testlib dbus
CONFIG += c++17 testcase
TARGET = enikk_tests
TEMPLATE = app

LIBS += -ldl
INCLUDEPATH += ../src

HEADERS += \
    ../src/backend.h \
    ../src/edge_canvas.h \
    ../src/event_server.h \
    ../src/graph_model.h \
    ../src/http_parser.h \
    ../src/nvml_collector.h \
    ../src/proc_collector.h \
    ../src/system_collector.h \
    ../src/tap_proxy.h \
    ../src/theme.h \
    ../src/timeline_canvas.h \
    ../src/translator.h \
    ../src/usage_graph.h

SOURCES += \
    enikk_tests.cpp \
    ../src/backend.cpp \
    ../src/edge_canvas.cpp \
    ../src/event_server.cpp \
    ../src/graph_model.cpp \
    ../src/http_parser.cpp \
    ../src/nvml_collector.cpp \
    ../src/proc_collector.cpp \
    ../src/system_collector.cpp \
    ../src/tap_proxy.cpp \
    ../src/theme.cpp \
    ../src/timeline_canvas.cpp \
    ../src/translator.cpp \
    ../src/usage_graph.cpp
