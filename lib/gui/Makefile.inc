noinst_LIBRARIES += gui/libenigma_gui.a

gui_libenigma_gui_a_SOURCES = \
	gui/eanimationticker.cpp \
	gui/ebutton.cpp \
	gui/ecanvas.cpp \
	gui/egauge.cpp \
	gui/elabel.cpp \
	gui/elistbox.cpp \
	gui/elistboxcontent.cpp \
	gui/epixmap.cpp \
	gui/erectangle.cpp \
	gui/epositiongauge.cpp \
	gui/eqrcode.cpp \
	gui/qrcodegen.c \
	gui/eslider.cpp \
	gui/estack.cpp \
	gui/esubtitle.cpp \
	gui/evideo.cpp \
	gui/ewidget.cpp \
	gui/ewidgetanimation.cpp \
	gui/ewidgetdesktop.cpp \
	gui/ewindow.cpp \
	gui/ewindowstyle.cpp \
	gui/ewindowstyleskinned.cpp

guiincludedir = $(pkgincludedir)/lib/gui
guiinclude_HEADERS = \
	gui/eanimationticker.h \
	gui/ebutton.h \
	gui/ecanvas.h \
	gui/egauge.h \
	gui/elabel.h \
	gui/elistbox.h \
	gui/elistboxcontent.h \
	gui/epixmap.h \
	gui/erectangle.h \
	gui/epositiongauge.h \
	gui/eqrcode.h \
	gui/qrcodegen.h \
	gui/eslider.h \
	gui/estack.h \
	gui/esubtitle.h \
	gui/evideo.h \
	gui/ewidget.h \
	gui/ewidgetanimation.h \
	gui/ewidgetdesktop.h \
	gui/ewindow.h \
	gui/ewindowstyle.h \
	gui/ewindowstyleskinned.h
