TARGET = wiicompiled_psp
OBJS = main.o
CFLAGS = -O2 -Wall -Wextra
CXXFLAGS = $(EXTRA_CXXFLAGS)
LIBS = -lpspdebug -lpspdisplay -lpspctrl -lpsprtc -lm
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = WiiCompiled PSP - Driving Test
BUILD_PRX = 1
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
