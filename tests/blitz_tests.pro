QT += core gui network pdf testlib
CONFIG += c++17 testcase
TARGET = blitz_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/theme.h ../src/tts/tts.h ../src/tts/ttsengine.h ../src/tts/engines.h ../src/tts/voicestore.h
SOURCES += blitz_tests.cpp ../src/backend.cpp ../src/theme.cpp ../src/tts/tts.cpp ../src/tts/engines.cpp ../src/tts/voicestore.cpp
