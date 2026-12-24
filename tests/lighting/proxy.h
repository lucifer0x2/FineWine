// Metal objects with a man in the middle: a device whose n-th allocation fails, and a command buffer that counts its encoders
// and how often they update a fence. For probe.mm.
#pragma once
#import <Metal/Metal.h>
#include <atomic>

struct Count { int allocations = 0, fail = 0, last = 0, encoders = 0, updates = 0; bool counting = false; }; // Allocations from `fail` to `last` fail.
inline Count counted;

@interface Between : NSProxy { @public id real; }
@end
@implementation Between
- (NSMethodSignature *)methodSignatureForSelector:(SEL)s { return [real methodSignatureForSelector:s]; }
- (BOOL)respondsToSelector:(SEL)s { return [real respondsToSelector:s]; }
- (BOOL)conformsToProtocol:(Protocol *)p { return [real conformsToProtocol:p]; }
- (void)forwardInvocation:(NSInvocation *)i { [i invokeWithTarget:real]; }
- (void)dealloc { [real release]; [super dealloc]; }
@end
template<class T> static T between(Class kind, T real) { Between *b = [kind alloc]; b->real = [real retain]; return (T)[b autorelease]; }

@interface FailingDevice : Between
@end
@implementation FailingDevice
- (BOOL)fails { return counted.counting && ++counted.allocations >= counted.fail && counted.fail && counted.allocations <= counted.last; }
- (id)newBufferWithLength:(NSUInteger)n options:(MTLResourceOptions)o { return [self fails] ? nil : [real newBufferWithLength:n options:o]; }
- (id)newTextureWithDescriptor:(MTLTextureDescriptor *)d { return [self fails] ? nil : [real newTextureWithDescriptor:d]; }
- (id)newAccelerationStructureWithSize:(NSUInteger)n { return [self fails] ? nil : [real newAccelerationStructureWithSize:n]; }
@end

@interface CountedEncoder : Between
@end
@implementation CountedEncoder
- (void)forwardInvocation:(NSInvocation *)i {
  if (counted.counting && [NSStringFromSelector(i.selector) hasPrefix:@"updateFence:"]) ++counted.updates;
  [i invokeWithTarget:real];
}
@end

@interface CountedBuffer : Between
@end
@implementation CountedBuffer
- (void)forwardInvocation:(NSInvocation *)i {
  [i invokeWithTarget:real];
  if (![NSStringFromSelector(i.selector) containsString:@"CommandEncoder"]) return;
  id encoder = nil;
  [i getReturnValue:&encoder];
  if (counted.counting) ++counted.encoders;
  encoder = between([CountedEncoder class], encoder);
  [i setReturnValue:&encoder];
}
@end
