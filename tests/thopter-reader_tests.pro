QT += core core-private gui network pdf testlib
CONFIG += c++17 testcase
TARGET = thopter-reader_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/theme.h ../src/tts/tts.h ../src/tts/ttsengine.h ../src/tts/engines.h ../src/tts/voicestore.h
SOURCES += thopter-reader_tests.cpp ../src/backend.cpp ../src/theme.cpp ../src/tts/tts.cpp ../src/tts/engines.cpp ../src/tts/voicestore.cpp
