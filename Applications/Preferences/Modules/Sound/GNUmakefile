# -*- mode: makefile-gmake -*-

include $(GNUSTEP_MAKEFILES)/common.make

BUNDLE_NAME = Sound
BUNDLE_EXTENSION = .preferences

$(BUNDLE_NAME)_PRINCIPAL_CLASS = Sound
$(BUNDLE_NAME)_STANDARD_INSTALL = no

$(BUNDLE_NAME)_RESOURCE_FILES = \
	$(wildcard Resources/*.tiff) \
	Resources/bundle.registry

ifneq (,$(findstring freebsd,$(GNUSTEP_TARGET_OS)))
Sound_OBJC_FILES = SoundFreeBSD.m ControlsDevice.m
Sound_RESOURCE_FILES += ../../../Controls/ControlsWidget.plist
vpath ControlsDevice.m ../../../Controls
else
$(BUNDLE_NAME)_OBJC_FILES= \
	Sound.m \
	Mixer.m

$(BUNDLE_NAME)_HEADERS= \
	Sound.h \
	Mixer.h

$(BUNDLE_NAME)_LANGUAGES = \
	English

$(BUNDLE_NAME)_LOCALIZED_RESOURCE_FILES= \
	Sound.gorm \
	Mixer.gorm

endif

-include GNUmakefile.preamble
include $(GNUSTEP_MAKEFILES)/bundle.make
-include GNUmakefile.postamble
