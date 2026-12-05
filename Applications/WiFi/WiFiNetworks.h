#import <Foundation/Foundation.h>

NSDictionary *WiFiLoadSettings(NSBundle *bundle);

@interface WiFiNetworks : NSObject
{
  NSString *interface;
  NSString *client;
  NSDictionary *eligible;
  NSDictionary *previous;
  NSMutableDictionary *temporary;
  BOOL refreshLease;
}
- (instancetype)initWithSettings:(NSDictionary *)settings;
- (NSDictionary *)linkStatus;
- (NSDictionary *)perform:(NSString *)operation network:(NSDictionary *)network;
@end
