# core-private is for QZipReader, the only zip reader Qt ships.
QT += core core-private gui qml quick quickcontrols2 network pdf

CONFIG += c++17 release
TARGET = thopter-reader
TEMPLATE = app

HEADERS += src/backend.h src/theme.h src/tts/tts.h src/tts/ttsengine.h src/tts/engines.h src/tts/voicestore.h
SOURCES += src/main.cpp src/backend.cpp src/theme.cpp src/tts/tts.cpp src/tts/engines.cpp src/tts/voicestore.cpp
RESOURCES += src/resources.qrc
