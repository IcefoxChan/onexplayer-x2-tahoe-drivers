#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#import <objc/message.h>
int main(int argc, char **argv) { @autoreleasepool {
  NSString *src = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:nil];
  id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
  printf("device %s class %s\n", dev.name.UTF8String, object_getClassName(dev));
  MTLCompileOptions *o = [MTLCompileOptions new]; o.languageVersion = MTLLanguageVersion2_4;
  NSError *err = nil;
  struct objc_super sup = { dev, class_getSuperclass(object_getClass(dev)) };
  id apple = ((id (*)(struct objc_super *, SEL, id, id, NSError **))objc_msgSendSuper)(&sup, @selector(newLibraryWithSource:options:error:), src, o, &err);
  if (!apple) { printf("compile failed: %s\n", err.description.UTF8String); return 1; }
  NSData *d = ((id (*)(id, SEL))objc_msgSend)(apple, sel_registerName("libraryDataContents"));
  [d writeToFile:@(argv[2]) atomically:YES];
  printf("metallib %lu bytes (%s)\n", (unsigned long)d.length, object_getClassName(apple));
  return 0; } }
