QT       += core gui
QT += multimedia network

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++11

# The following define makes your compiler emit warnings if you use
# any Qt feature that has been marked deprecated (the exact warnings
# depend on your compiler). Please consult the documentation of the
# deprecated API in order to know how to port your code away from it.
DEFINES += QT_DEPRECATED_WARNINGS

# You can also make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
# You can also select to disable deprecated APIs only up to a certain version of Qt.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

SOURCES += \
    main.cpp \
    widget.cpp \
    videowidget.cpp \
    decoderthread.cpp \
    biliresolver.cpp

HEADERS += \
    widget.h \
    videowidget.h \
    decoderthread.h \
    biliresolver.h

FORMS += \
    widget.ui

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target

FFMPEG_DIR = E:/ffmpeg/ffmpeg_RIGHT/ffmpeg-master-latest-win64-gpl-shared

INCLUDEPATH += $$PWD/ffmpeg/include

LIBS += -L$$PWD/ffmpeg/lib \
        -lavformat   \
        -lavcodec    \
        -lavutil     \
        -lswscale    \
        -lswresample

# 每次构建后自动把 FFmpeg DLL 复制到可执行目录
win32 {
    FFMPEG_BIN = $${FFMPEG_DIR}/bin
    FFMPEG_BIN ~= s,/,\\,g
    DESTDIR_WIN = $$OUT_PWD
    DESTDIR_WIN ~= s,/,\\,g
    QMAKE_POST_LINK += xcopy /Y /I \"$${FFMPEG_BIN}\\*.dll\" \"$${DESTDIR_WIN}\" $$escape_expand(\n\t)
}
