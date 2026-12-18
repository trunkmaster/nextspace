#import <AppKit/AppKit.h>
#import <SystemKit/OSESystemInfo.h>

@interface BatteryView : NSView
{
  OSEBatteryStatus battery;
  BOOL available;
}
- (void)setBatteryStatus:(OSEBatteryStatus)status;
- (void)setUnavailable;
@end
