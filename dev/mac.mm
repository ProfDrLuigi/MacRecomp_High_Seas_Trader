#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include "game.h"
#include <array>
#include <stdexcept>
using namespace hst;

static NSString* const title=@"High Seas Trader";
static NSString* const version=@"DOS 1.1\nWrapper 1.0.0";
static void alert(NSString* message) {
    NSAlert* panel=[NSAlert new];
    panel.messageText=title;
    panel.informativeText=message;
    [panel runModal];
}

static NSString* const shader=@R"(
#include <metal_stdlib>
using namespace metal;
struct Vert { float4 position [[position]]; float2 uv; };
vertex Vert vertexMain(uint n [[vertex_id]]) {
    float2 p=float2((n<<1)&2,n&2);
    return {float4(p.x*2-1,1-p.y*2,0,1),p};
}
fragment float4 fragmentMain(Vert v [[stage_in]],texture2d<float> image [[texture(0)]]) {
    constexpr sampler pixel(coord::normalized,filter::nearest,address::clamp_to_edge);
    return image.sample(pixel,v.uv);
}
)";

@interface GameView : NSView
@end
@implementation GameView {
    std::unique_ptr<Session> game;
    std::unique_ptr<AudioDevice> sound;
    std::array<uint32_t,width*height> pixels;
    CAMetalLayer* surface;
    id<MTL4CommandQueue> queue;
    id<MTL4CommandBuffer> commands;
    id<MTL4CommandAllocator> allocator;
    id<MTLRenderPipelineState> pipeline;
    id<MTLTexture> texture;
    id<MTL4ArgumentTable> bindings;
    id<MTLResidencySet> residency;
    id<MTLSharedEvent> fence;
    uint64_t frame;
    int buttons;
    BOOL cursorHidden;
}
-(instancetype)initWithHome:(const Path&)home {
    if(!(self=[super initWithFrame:NSMakeRect(0,0,960,720)]))return nil;
    game=std::make_unique<Session>(home);
    sound=std::make_unique<AudioDevice>(*game);
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    queue=[gpu newMTL4CommandQueue];
    allocator=[gpu newCommandAllocator];
    commands=[gpu newCommandBuffer];
    fence=[gpu newSharedEvent];
    surface=[CAMetalLayer layer];
    surface.device=gpu;
    surface.pixelFormat=MTLPixelFormatBGRA8Unorm;
    surface.opaque=YES;
    self.wantsLayer=YES;
    self.layer=surface;
    NSError* error=nil;
    id<MTLLibrary> library=[gpu newLibraryWithSource:shader options:nil error:&error];
    MTL4LibraryFunctionDescriptor* vertex=[MTL4LibraryFunctionDescriptor new];
    vertex.library=library;
    vertex.name=@"vertexMain";
    MTL4LibraryFunctionDescriptor* fragment=[MTL4LibraryFunctionDescriptor new];
    fragment.library=library;
    fragment.name=@"fragmentMain";
    MTL4RenderPipelineDescriptor* desc=[MTL4RenderPipelineDescriptor new];
    desc.vertexFunctionDescriptor=vertex;
    desc.fragmentFunctionDescriptor=fragment;
    desc.colorAttachments[0].pixelFormat=surface.pixelFormat;
    id<MTL4Compiler> compiler=[gpu newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
    pipeline=[compiler newRenderPipelineStateWithDescriptor:desc compilerTaskOptions:nil error:&error];
    MTLTextureDescriptor* spec=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:surface.pixelFormat width:width height:height mipmapped:NO];
    spec.storageMode=MTLStorageModeShared;
    spec.usage=MTLTextureUsageShaderRead;
    texture=[gpu newTextureWithDescriptor:spec];
    MTL4ArgumentTableDescriptor* args=[MTL4ArgumentTableDescriptor new];
    args.maxTextureBindCount=1;
    bindings=[gpu newArgumentTableWithDescriptor:args error:&error];
    [bindings setTexture:texture.gpuResourceID atIndex:0];
    residency=[gpu newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    [residency addAllocation:texture];
    [residency commit];
    if(!pipeline||!queue||!allocator||!commands||!texture||!bindings||!residency||!fence)
        throw std::runtime_error(error.localizedDescription.UTF8String ?: "Metal 4 unavailable");
    return self;
}
-(BOOL)acceptsFirstResponder {return YES;}
-(void)restoreCursor {
    if(cursorHidden){[NSCursor unhide];cursorHidden=NO;}
    buttons=0;
}
-(void)updateTrackingAreas {
    for(NSTrackingArea* area in self.trackingAreas)[self removeTrackingArea:area];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:self.bounds
        options:NSTrackingMouseEnteredAndExited|NSTrackingMouseMoved|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect
        owner:self userInfo:nil]];
    [super updateTrackingAreas];
}
-(void)mouseExited:(NSEvent*)e {[self restoreCursor];}
-(void)mouseMoved:(NSEvent*)e {
    NSPoint pos=[self convertPoint:e.locationInWindow fromView:nil];
    NSSize size=self.bounds.size;
    double w=std::min(size.width,size.height*4/3),h=w*3/4;
    if(!cursorHidden){[NSCursor hide];cursorHidden=YES;}
    game->pointer((pos.x-(size.width-w)/2)*width/w,(size.height-pos.y-(size.height-h)/2)*height/h,buttons);
}
-(void)mouseDragged:(NSEvent*)e {[self mouseMoved:e];}
-(void)rightMouseDragged:(NSEvent*)e {[self mouseMoved:e];}
-(void)mouseDown:(NSEvent*)e {buttons|=1;[self mouseMoved:e];}
-(void)mouseUp:(NSEvent*)e {buttons&=~1;[self mouseMoved:e];}
-(void)rightMouseDown:(NSEvent*)e {buttons|=2;[self mouseMoved:e];}
-(void)rightMouseUp:(NSEvent*)e {buttons&=~2;[self mouseMoved:e];}
-(void)keyDown:(NSEvent*)event {
    for(NSUInteger i=0;i<event.characters.length;i++){
        int k=[event.characters characterAtIndex:i];
        game->key(k==127?8:k==10?13:k);
    }
}
-(void)render:(NSTimer*)timer {
    @autoreleasepool {
        try {
            if(!game->frame(pixels.data())){[NSApp terminate:nil];return;}
            if(frame&&![fence waitUntilSignaledValue:frame timeoutMS:100])return;
            NSSize size=[self convertSizeToBacking:self.bounds.size];
            if(size.width<1||size.height<1)return;
            surface.drawableSize=size;
            id<CAMetalDrawable> drawable=[surface nextDrawable];
            if(!drawable)return;
            [texture replaceRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:width*4];
            [allocator reset];
            [commands beginCommandBufferWithAllocator:allocator];
            [commands useResidencySet:residency];
            MTL4RenderPassDescriptor* pass=[MTL4RenderPassDescriptor new];
            auto target=pass.colorAttachments[0];
            target.texture=drawable.texture;
            target.loadAction=MTLLoadActionClear;
            target.storeAction=MTLStoreActionStore;
            target.clearColor=MTLClearColorMake(0,0,0,1);
            id<MTL4RenderCommandEncoder> encoder=[commands renderCommandEncoderWithDescriptor:pass];
            double w=std::min(size.width,size.height*4/3),h=w*3/4;
            [encoder setViewport:MTLViewport{(size.width-w)/2,(size.height-h)/2,w,h,0,1}];
            [encoder setRenderPipelineState:pipeline];
            [encoder setArgumentTable:bindings atStages:MTLRenderStageFragment];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [encoder endEncoding];
            [commands endCommandBuffer];
            [queue waitForDrawable:drawable];
            [queue commit:&commands count:1];
            [queue signalDrawable:drawable];
            [queue signalEvent:fence value:++frame];
            [drawable present];
        } catch(const std::exception& e){[timer invalidate];[self restoreCursor];alert(@(e.what()));[NSApp terminate:nil];}
    }
}
@end

@interface App : NSObject<NSApplicationDelegate,NSWindowDelegate>
@end
@implementation App {
    NSWindow* window;
    GameView* view;
    NSTimer* timer;
}
-(void)applicationDidFinishLaunching:(NSNotification*)note {
    [NSApp activate];
    NSMenu* menu=[NSMenu new];
    NSMenuItem* app=[NSMenuItem new];
    [menu addItem:app];
    app.submenu=[NSMenu new];
    [app.submenu addItemWithTitle:@"About High Seas Trader" action:@selector(about:) keyEquivalent:@""];
    [app.submenu addItemWithTitle:@"Quit High Seas Trader" action:@selector(terminate:) keyEquivalent:@"q"];
    NSApp.mainMenu=menu;
    NSString* base=[NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory,NSUserDomainMask,YES) firstObject];
    Path home=Path(base.fileSystemRepresentation)/"High Seas Trader";
    if(const char* override=getenv("HST_HOME"))home=override;
    while(!installed(home)){
        NSOpenPanel* panel=[NSOpenPanel openPanel];
        panel.title=title;
        panel.message=[version stringByAppendingString:@"\n\nChoose your English HST.ISO to install the game."];
        panel.prompt=@"Install";
        if([panel runModal]!=NSModalResponseOK){[NSApp terminate:nil];return;}
        try {install(panel.URL.fileSystemRepresentation,home);}
        catch(const std::exception& e){alert(@(e.what()));}
    }
    try {view=[[GameView alloc] initWithHome:home];}
    catch(const std::exception& e){alert(@(e.what()));[NSApp terminate:nil];return;}
    NSScreen* screen=NSScreen.mainScreen;
    auto bounds=screen.visibleFrame;
    double w=std::min({960.,bounds.size.width-20,(bounds.size.height-60)*4/3});
    window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,w,w*3/4)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO screen:screen];
    window.delegate=self;
    window.title=title;
    window.contentView=view;
    window.contentMinSize=NSMakeSize(320,240);
    window.contentAspectRatio=NSMakeSize(4,3);
    window.acceptsMouseMovedEvents=YES;
    [window setFrameOrigin:NSMakePoint(NSMidX(bounds)-window.frame.size.width/2,NSMidY(bounds)-window.frame.size.height/2)];
    [window makeKeyAndOrderFront:nil];
    [window makeFirstResponder:view];
    timer=[NSTimer scheduledTimerWithTimeInterval:1./60 target:view selector:@selector(render:) userInfo:nil repeats:YES];
}
-(void)about:(id)sender {alert(version);}
-(void)windowDidResignKey:(NSNotification*)note {[view restoreCursor];}
-(void)applicationWillTerminate:(NSNotification*)note {[timer invalidate];[view restoreCursor];}
-(BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app {return YES;}
@end
int main(){
    @autoreleasepool {
        NSApplication* app=NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        App* delegate=[App new];
        app.delegate=delegate;
        [app run];
    }
}
