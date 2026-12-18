QT       += core gui widgets gui-private
CONFIG   += c++17
TARGET    = MixUp
TEMPLATE  = app

# QRetro, configured the same way derailleur does it
DEFINES += QRETRO_INTERNAL
CONFIG  += QRETRO_CONFIG_NO_GAMEPAD
CONFIG  += QRETRO_CONFIG_NO_LOCATION
CONFIG  += QRETRO_CONFIG_NO_MIDI
CONFIG  += QRETRO_CONFIG_NO_SENSORS
CONFIG  += QRETRO_CONFIG_NO_SYSTEMINFO
include(QRetro/QRetro.pri)

SOURCES += main.cpp FsLearner.cpp FsProfile.cpp FsLibrary.cpp FsGame.cpp FsBot.cpp FsWindow.cpp FsLoading.cpp FsToolWindow.cpp FsHostPicker.cpp FsGameFilter.cpp FsCatalog.cpp FsSaveImport.cpp
HEADERS += FsLearner.h FsProfile.h FsLibrary.h FsGame.h FsWindow.h FsLoading.h FsToolWindow.h FsHostPicker.h FsGameFilter.h FsCatalog.h FsSaveImport.h

# The icon shown on the exe (Windows) and in the window
RC_ICONS   = mixup.ico
RESOURCES += mixup_icon.qrc
