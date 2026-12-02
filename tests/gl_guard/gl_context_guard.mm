#define GL_SILENCE_DEPRECATION 1
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <unistd.h>

@interface NSOpenGLContext (StrataContextGuard)
- (instancetype)strata_guarded_initWithFormat:(NSOpenGLPixelFormat*)format
                                 shareContext:(NSOpenGLContext*)share;
@end

@implementation NSOpenGLContext (StrataContextGuard)

+ (void)load {
    Method original = class_getInstanceMethod([NSOpenGLContext class], @selector(initWithFormat:shareContext:));
    Method guarded = class_getInstanceMethod([NSOpenGLContext class], @selector(strata_guarded_initWithFormat:shareContext:));
    method_exchangeImplementations(original, guarded);
}

- (instancetype)strata_guarded_initWithFormat:(NSOpenGLPixelFormat*)format
                                 shareContext:(NSOpenGLContext*)share {
    static const char marker[] = "STRATA_GL_CONTEXT_CREATED\n";
    (void)!write(STDERR_FILENO, marker, sizeof(marker) - 1);
    return [self strata_guarded_initWithFormat:format shareContext:share];
}

@end
