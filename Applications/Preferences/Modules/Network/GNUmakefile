include $(GNUSTEP_MAKEFILES)/common.make

BUNDLE_NAME = Network
BUNDLE_EXTENSION = .preferences

Network_PRINCIPAL_CLASS = Network
Network_STANDARD_INSTALL = no
Network_OBJC_FILES = Network.m WiFiNetworks.m
vpath WiFiNetworks.m ../../../WiFi
Network_RESOURCE_FILES = bundle.registry ../../../WiFi/WiFi.tiff ../../../WiFi/WiFiWidget.plist
ADDITIONAL_INCLUDE_DIRS += -I../.. -I../../../WiFi

include $(GNUSTEP_MAKEFILES)/bundle.make
