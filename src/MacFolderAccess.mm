#include "MacFolderAccess.h"
#import <Cocoa/Cocoa.h>
#import <Security/Security.h>

namespace MacFolderAccess {
namespace {
struct State {
    NSMutableDictionary<NSString*, NSData*>* bookmarks = [NSMutableDictionary new];
    NSMutableDictionary<NSString*, NSURL*>* active = [NSMutableDictionary new];
    NSURL* store = nil;
    NSString* last = @"";
    std::string loadError;
};
State& GetState() {
    static State state;
    return state;
}
std::string ErrorText(NSError* error) {
    return error ? std::string(error.localizedDescription.UTF8String) : "Folder access could not be restored.";
}
bool Save(std::string& error) {
    auto& state = GetState();
    NSError* failure = nil;
    NSDictionary* values = @{@"folders": state.bookmarks, @"last": state.last};
    NSData* data = [NSPropertyListSerialization dataWithPropertyList:values
        format:NSPropertyListBinaryFormat_v1_0 options:0 error:&failure];
    if (!data || ![data writeToURL:state.store options:NSDataWritingAtomic error:&failure]) {
        error = ErrorText(failure);
        return false;
    }
    return true;
}
}

bool IsSandboxed() {
    static const bool sandboxed = [] {
        SecTaskRef task = SecTaskCreateFromSelf(nullptr);
        CFTypeRef value = SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.security.app-sandbox"), nullptr);
        const bool result = value && CFEqual(value, kCFBooleanTrue);
        if (value) CFRelease(value);
        CFRelease(task);
        return result;
    }();
    return sandboxed;
}

void Shutdown() {
    @autoreleasepool {
        auto& state = GetState();
        for (NSURL* url in state.active.allValues) [url stopAccessingSecurityScopedResource];
        [state.active removeAllObjects];
    }
}

std::string Restore(const std::string& configDirectory) {
    if (!IsSandboxed()) return {};
    @autoreleasepool {
        Shutdown();
        auto& state = GetState();
        [state.bookmarks removeAllObjects];
        state.last = @"";
        state.loadError.clear();
        NSURL* directory = [NSURL fileURLWithPath:@(configDirectory.c_str()) isDirectory:YES];
        state.store = [directory URLByAppendingPathComponent:@"folder-bookmarks.plist"];
        NSError* error = nil;
        if (![[NSFileManager defaultManager] createDirectoryAtURL:directory
                withIntermediateDirectories:YES attributes:nil error:&error]) {
            return state.loadError = ErrorText(error);
        }
        if (![[NSFileManager defaultManager] fileExistsAtPath:state.store.path]) return {};
        NSData* data = [NSData dataWithContentsOfURL:state.store options:0 error:&error];
        id values = data ? [NSPropertyListSerialization propertyListWithData:data
            options:NSPropertyListImmutable format:nil error:&error] : nil;
        if (![values isKindOfClass:[NSDictionary class]] ||
            ![values[@"folders"] isKindOfClass:[NSDictionary class]] ||
            ![values[@"last"] isKindOfClass:[NSString class]]) {
            return state.loadError = error ? ErrorText(error) : "Invalid folder bookmark file.";
        }
        for (id key in values[@"folders"]) {
            if (![key isKindOfClass:[NSString class]] ||
                ![values[@"folders"][key] isKindOfClass:[NSData class]]) {
                return state.loadError = "Invalid folder bookmark entry.";
            }
        }
        [state.bookmarks addEntriesFromDictionary:values[@"folders"]];
        state.last = values[@"last"];
        std::string failures;
        bool changed = false;
        for (NSString* oldPath in state.bookmarks.allKeys) {
            BOOL stale = NO;
            NSURL* url = [NSURL URLByResolvingBookmarkData:state.bookmarks[oldPath]
                options:NSURLBookmarkResolutionWithSecurityScope | NSURLBookmarkResolutionWithoutUI
                relativeToURL:nil bookmarkDataIsStale:&stale error:&error];
            if (!url || ![url startAccessingSecurityScopedResource]) {
                failures += "• " + std::string(oldPath.UTF8String) + "\n";
                continue;
            }
            // Balance duplicate grants if two bookmarks now resolve to one folder.
            if (state.active[url.path]) [url stopAccessingSecurityScopedResource];
            else state.active[url.path] = url;
            if (stale || ![oldPath isEqualToString:url.path]) {
                NSData* renewed = [url bookmarkDataWithOptions:NSURLBookmarkCreationWithSecurityScope
                    includingResourceValuesForKeys:nil relativeToURL:nil error:&error];
                if (!renewed) {
                    failures += "• " + std::string(oldPath.UTF8String) + "\n";
                    continue;
                }
                [state.bookmarks removeObjectForKey:oldPath];
                state.bookmarks[url.path] = renewed;
                if ([state.last isEqualToString:oldPath]) state.last = url.path;
                changed = true;
            }
        }
        if (changed) {
            std::string saveError;
            if (!Save(saveError)) failures += saveError;
        }
        return failures;
    }
}

Selection Choose(const std::string& title, const std::string& initialDirectory,
                 std::string& selectedDirectory, std::string& error) {
    @autoreleasepool {
        auto& state = GetState();
        if (IsSandboxed() && !state.loadError.empty()) {
            error = state.loadError;
            return Selection::Failed;
        }
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.title = @(title.c_str());
        panel.canChooseDirectories = YES;
        panel.canChooseFiles = NO;
        panel.allowsMultipleSelection = NO;
        if (!initialDirectory.empty()) panel.directoryURL = [NSURL fileURLWithPath:@(initialDirectory.c_str())];
        if ([panel runModal] != NSModalResponseOK) return Selection::Cancelled;
        NSURL* url = panel.URL;
        if (IsSandboxed()) {
            NSError* failure = nil;
            NSData* bookmark = [url bookmarkDataWithOptions:NSURLBookmarkCreationWithSecurityScope
                includingResourceValuesForKeys:nil relativeToURL:nil error:&failure];
            if (!bookmark) {
                error = ErrorText(failure);
                return Selection::Failed;
            }
            // Resolve the bookmark to obtain the security-scoped URL. The URL
            // returned by the open panel grants immediate access but is not
            // necessarily a security-scoped URL itself.
            BOOL stale = NO;
            NSURL* scoped = [NSURL URLByResolvingBookmarkData:bookmark
                options:NSURLBookmarkResolutionWithSecurityScope | NSURLBookmarkResolutionWithoutUI
                relativeToURL:nil bookmarkDataIsStale:&stale error:&failure];
            if (!scoped || ![scoped startAccessingSecurityScopedResource]) {
                error = ErrorText(failure);
                return Selection::Failed;
            }
            NSData* previous = state.bookmarks[url.path];
            NSString* last = state.last;
            state.bookmarks[url.path] = bookmark;
            state.last = url.path;
            if (!Save(error)) {
                if (previous) state.bookmarks[url.path] = previous;
                else [state.bookmarks removeObjectForKey:url.path];
                state.last = last;
                [scoped stopAccessingSecurityScopedResource];
                return Selection::Failed;
            }
            if (state.active[url.path]) [scoped stopAccessingSecurityScopedResource];
            else state.active[url.path] = scoped;
        }
        selectedDirectory = url.path.UTF8String;
        return Selection::Selected;
    }
}

std::string LastFolder() {
    auto& state = GetState();
    return state.active[state.last] ? std::string(state.last.UTF8String) : std::string();
}

bool IsAccessRoot(const std::string& path) {
    if (!IsSandboxed()) return false;
    @autoreleasepool {
        NSString* normalized = [@(path.c_str()) stringByStandardizingPath];
        return [normalized isEqualToString:NSHomeDirectory()] || GetState().active[normalized] != nil;
    }
}
}
