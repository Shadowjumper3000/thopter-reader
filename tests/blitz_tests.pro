QT += core core-private gui network pdf testlib
CONFIG += c++17 testcase
TARGET = blitz_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/theme.h
SOURCES += blitz_tests.cpp ../src/backend.cpp ../src/theme.cpp
