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

SOURCES += main.cpp FsLearner.cpp FsProfile.cpp FsLibrary.cpp FsGame.cpp FsBot.cpp FsWindow.cpp FsLoading.cpp FsToolWindow.cpp FsGameFilter.cpp FsCatalog.cpp FsSaveImport.cpp \
           FsTheme.cpp FsPad.cpp FsUi.cpp FsPage.cpp FsMatch.cpp FsNewMatch.cpp FsDraft.cpp FsMatchScreens.cpp FsSettingsPage.cpp FsThreadLoad.cpp FsLog.cpp
HEADERS += FsLearner.h FsProfile.h FsLibrary.h FsGame.h FsWindow.h FsLoading.h FsToolWindow.h FsGameFilter.h FsCatalog.h FsSaveImport.h \
           FsTheme.h FsPad.h FsUi.h FsPage.h FsMatch.h FsNewMatch.h FsDraft.h FsMatchScreens.h FsSettingsPage.h FsThreadLoad.h FsLog.h

# The icon shown on the exe (Windows) and in the window
RC_ICONS   = mixup.ico
RESOURCES += mixup_icon.qrc
