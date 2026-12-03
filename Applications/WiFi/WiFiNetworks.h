#import <Foundation/Foundation.h>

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
- (NSDictionary *)perform:(NSString *)operation network:(NSDictionary *)network;
@end
