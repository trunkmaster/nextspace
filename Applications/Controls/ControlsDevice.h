#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, ControlsChannel) {
  ControlsBrightness,
  ControlsVolume
};

typedef struct {
  NSInteger percent; // -1 when the device cannot be read.
  BOOL muted;
} ControlsReading;

NSDictionary *ControlsLoadSettings(NSBundle *bundle);
ControlsReading ControlsRead(NSDictionary *settings, ControlsChannel channel);
NSInteger ControlsClampBrightness(NSDictionary *settings, NSInteger percent);
BOOL ControlsWrite(NSDictionary *settings, ControlsChannel channel, NSInteger percent);
BOOL ControlsToggleMute(NSDictionary *settings);
