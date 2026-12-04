QT += core core-private gui network pdf testlib
CONFIG += c++17 testcase
TARGET = thopter-reader_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/theme.h
SOURCES += thopter-reader_tests.cpp ../src/backend.cpp ../src/theme.cpp
