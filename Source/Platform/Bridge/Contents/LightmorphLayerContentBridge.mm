//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/Contents/LightmorphLayerContentBridge.h"
#import "Bridge/Contents/LightmorphLayerContent+Private.h"
#import "include/LightmorphLayerEncodedContent.h"
#import "include/LightmorphLayerImageContent.h"
#import "Bridge/LightmorphRenderContext+Private.h"
#import "Bridge/Shapes/LightmorphShapeLayer+Private.h"
#include "Scene/EncodedContent.h"
#include "Scene/ImageContent.h"
#include "Metal/Contents/ContentRegistry.h"
#include "Metal/TaskRecorder.h"
#include "Scene/ShapeContent.h"
#import "Bridge/LightmorphLayerOutput+Private.h"
#include <array>
#include <unordered_map>

namespace lightmorph::bridge {
namespace {
NSMapTable<NSValue *, id<LightmorphLayerContent>> *bridges() {
    static NSMapTable *values;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        values = [NSMapTable strongToWeakObjectsMapTable];
    });
    return values;
}

/// The model of an external Objective-C content: size, invalidation and preparation state forwarded
/// to the object. Rasterization belongs to `AppleContentRasterizer`.
class AppleContent : public lightmorph::LayerContent {
public:
    explicit AppleContent(id<LightmorphLayerContent> value) : value_(value) {
        observer_ = [[NSNotificationCenter defaultCenter] addObserverForName:LightmorphLayerContentDidChangeNotification object:value queue:nil usingBlock:^(NSNotification *notification) {
            didChange([notification.userInfo[LightmorphContentLayoutOnlyKey] boolValue]);
        }];
    }
    ~AppleContent() override {
        [[NSNotificationCenter defaultCenter] removeObserver:observer_];
    }
    id<LightmorphLayerContent> bridge() const { return value_; }
    Size contentSize(double scale) override {
        const auto size = [value_ contentSizeForRenderScale:scale];
        return {size.width, size.height};
    }
    Size rasterSize(double scale) override {
        const auto size = LightmorphContentRasterSize(value_, scale);
        return {size.width, size.height};
    }
    bool isImageContent() const override { return [value_ isKindOfClass:LightmorphLayerImageContent.class]; }
    bool requiresHighPrecisionTexture() const override {
        return [value_ respondsToSelector:@selector(requiresHighPrecisionTexture)] && [value_ requiresHighPrecisionTexture];
    }
    RenderState preparationState() const override {
        return [value_ respondsToSelector:@selector(lightmorph_preparationState)] ? static_cast<RenderState>([(id<LightmorphContentPreparation>)value_ lightmorph_preparationState]) : RenderState::Ready;
    }
private:
    id<LightmorphLayerContent> value_;
    id observer_;
};

/// The rasterizer of an external Objective-C content: the rendering callbacks with the render
/// context copied in and out, so the callback's context mutations reach the renderer.
class AppleContentRasterizer : public metal::ContentRasterizer {
public:
    explicit AppleContentRasterizer(AppleContent &content) : content_(content) {}
    lightmorph::LayerContent &model() const override { return content_; }
    bool render(id<MTLTexture> texture, CGRect rect, metal::RenderContext &context) override {
        // The object encodes into the command buffer itself: the frame's earlier work is encoded
        // first, and what the renderer encodes for it meanwhile is encoded as it asks.
        const metal::TaskRecordingSuspension suspension;
        const metal::RenderPassTask openOnEntry = context.currentRenderTask;
        LightmorphRenderContext *pass = [LightmorphRenderContext _contextWithCppContext:context];
        const bool result = [content_.bridge() renderContentToTexture:texture atlasRect:rect inContext:pass];
        context = [pass _cppRenderContext];
        metal::endRenderPassLeftOpenByCallback(context, openOnEntry, "an external content's rendering", openPassGate_);
        return result;
    }
    id<MTLTexture> standaloneTexture(CGSize size, metal::RenderContext &context) override {
        id<LightmorphLayerContent> value = content_.bridge();
        if (![value respondsToSelector:@selector(standaloneTextureForTargetPixelSize:inContext:)]) {
            return nil;
        }
        const metal::TaskRecordingSuspension suspension;
        const metal::RenderPassTask openOnEntry = context.currentRenderTask;
        LightmorphRenderContext *pass = [LightmorphRenderContext _contextWithCppContext:context];
        id<MTLTexture> texture = [value standaloneTextureForTargetPixelSize:size inContext:pass];
        context = [pass _cppRenderContext];
        metal::endRenderPassLeftOpenByCallback(context, openOnEntry, "an external content's standalone texture", openPassGate_);
        return texture;
    }
    void discardUnrenderedTextures() override {
        // A subclass of a built-in content that calls its superclass renders through the
        // superclass's own rasterizer.
        id<LightmorphLayerContent> value = content_.bridge();
        if ([value respondsToSelector:@selector(_discardUnrenderedTextures)]) {
            [(id<LightmorphCppContentBridge>)value _discardUnrenderedTextures];
        }
    }
private:
    AppleContent &content_;
    DiagnosticGate openPassGate_;
};

std::shared_ptr<metal::ContentRasterizer> createAppleContentRasterizer(const std::shared_ptr<lightmorph::LayerContent> &content) {
    return std::make_shared<AppleContentRasterizer>(static_cast<AppleContent &>(*content));
}

void registerAppleContentRasterizer() {
    static const bool registered = [] {
        // The drawing callback reads the application's state.
        metal::registerContentRasterizerFactory(
            {.matches = metal::matchesContent<AppleContent>, .create = createAppleContentRasterizer, .frozenInput = false}
        );
        return true;
    }();
    (void)registered;
}

std::unordered_map<void *, std::weak_ptr<lightmorph::LayerContent>> externalContents;

struct ContentBridgeEntry {
    Class bridgeClass;
    bool (*matches)(const lightmorph::LayerContent &content);
};

/// Adding a built-in content: its Core header, one row here, and one row in the Metal content registry.
const std::array<ContentBridgeEntry, 4> &builtInContents() {
    static const std::array<ContentBridgeEntry, 4> entries = {{
        {LightmorphLayerOutputContent.class, metal::matchesContent<lightmorph::LayerOutputContent>},
        {LightmorphLayerImageContent.class, metal::matchesContent<lightmorph::ImageContent>},
        {LightmorphShapeLayerContent.class, metal::matchesContent<lightmorph::ShapeContent>},
        {LightmorphLayerEncodedContent.class, metal::matchesContent<lightmorph::EncodedContent>},
    }};
    return entries;
}
} // namespace

// Exact classes only: a subclass overriding the rendering callbacks keeps its own behavior through
// the external path.
bool isBuiltInContent(id<LightmorphLayerContent> value) {
    Class type = [value class];
    for (const auto &entry : builtInContents()) {
        if (entry.bridgeClass == type) {
            return true;
        }
    }
    return false;
}
void registerContentBridge(id<LightmorphLayerContent> bridge, const lightmorph::LayerContent *value) {
    @synchronized (bridges()) {
        [bridges() setObject:bridge forKey:[NSValue valueWithPointer:value]];
    }
}
void unregisterContentBridge(const lightmorph::LayerContent *value, id bridge) {
    @synchronized (bridges()) {
        id current = [bridges() objectForKey:[NSValue valueWithPointer:value]];
        if (!current || current == bridge) {
            [bridges() removeObjectForKey:[NSValue valueWithPointer:value]];
        }
    }
}
std::shared_ptr<lightmorph::LayerContent> content(id<LightmorphLayerContent> value) {
    if (!value) {
        return nullptr;
    }
    if (isBuiltInContent(value)) {
        return [(id<LightmorphCppContentBridge>)value _cppContent];
    }
    registerAppleContentRasterizer();
    @synchronized (bridges()) {
        std::erase_if(externalContents, [](const auto &entry) { return entry.second.expired(); });
        auto &cached = externalContents[(__bridge void *)value];
        if (auto existing = cached.lock()) {
            return existing;
        }
        auto result = std::make_shared<AppleContent>(value);
        cached = result;
        return result;
    }
}
id<LightmorphLayerContent> contentBridge(std::shared_ptr<lightmorph::LayerContent> value) {
    if (!value) {
        return nil;
    }
    if (auto external = std::dynamic_pointer_cast<AppleContent>(value)) {
        return external->bridge();
    }
    @synchronized (bridges()) {
        id<LightmorphLayerContent> existing = [bridges() objectForKey:[NSValue valueWithPointer:value.get()]];
        if (existing) {
            return existing;
        }
        for (const auto &entry : builtInContents()) {
            if (entry.matches(*value)) {
                return [(id<LightmorphCppContentBridge>)[entry.bridgeClass alloc] _initWithCppContent:value];
            }
        }
        return nil;
    }
}
} // namespace lightmorph::bridge
