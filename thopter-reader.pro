# core-private is for QZipReader, the only zip reader Qt ships.
QT += core core-private gui qml quick quickcontrols2 network pdf

CONFIG += c++17 release
TARGET = thopter-reader
TEMPLATE = app

HEADERS += src/backend.h src/theme.h
SOURCES += src/main.cpp src/backend.cpp src/theme.cpp
RESOURCES += src/resources.qrc
