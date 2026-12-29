#import <AppKit/AppKit.h>
#import <SystemKit/OSESystemInfo.h>

@interface BatteryView : NSView
{
  OSEBatteryStatus battery;
}
- (void)setBatteryStatus:(OSEBatteryStatus)status;
@end
