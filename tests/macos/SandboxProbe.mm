// Diagnostic executable: uses the actual PTY implementation and reports the
// capabilities of the signed process without changing user files or secrets.
#import <Foundation/Foundation.h>
#import <Cocoa/Cocoa.h>
#import <Security/Security.h>
#include "LocalTerminalManager.h"
#include "MacFolderAccess.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <cassert>

// Keep the probe independent of the app's log files and SSH session manager.
void SSHLogWrite(const std::string&) {}

static void CheckBookmarks(bool restoreOnly) {
    NSString* directory = [NSHomeDirectory() stringByAppendingPathComponent:@"oceanterm-bookmark-probe"];
    NSString* folder = [directory stringByAppendingPathComponent:@"授权 folder"];
    NSString* store = [directory stringByAppendingPathComponent:@"folder-bookmarks.plist"];
    NSFileManager* files = [NSFileManager defaultManager];
    NSError* error = nil;
    if (!restoreOnly) {
        assert([files createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:&error]);
        NSURL* url = [NSURL fileURLWithPath:folder isDirectory:YES];
        NSData* bookmark = [url bookmarkDataWithOptions:NSURLBookmarkCreationWithSecurityScope
            includingResourceValuesForKeys:nil relativeToURL:nil error:&error];
        assert(bookmark);
        assert(([@{@"folders": @{folder: bookmark}, @"last": folder} writeToFile:store atomically:YES]));
    }
    const auto result = MacFolderAccess::Restore(directory.UTF8String);
    if (!result.empty()) std::fprintf(stderr, "Bookmark restore: %s\n", result.c_str());
    assert(result.empty());
    assert(MacFolderAccess::LastFolder() == folder.UTF8String);
    assert(MacFolderAccess::IsAccessRoot(folder.UTF8String));
    assert(!MacFolderAccess::IsAccessRoot((std::string(folder.UTF8String) + "/child")));
    NSString* testFile = [folder stringByAppendingPathComponent:@"read-write.txt"];
    assert([@"bookmark probe" writeToFile:testFile atomically:YES encoding:NSUTF8StringEncoding error:&error]);
    assert([[NSString stringWithContentsOfFile:testFile encoding:NSUTF8StringEncoding error:&error] isEqualToString:@"bookmark probe"]);
    MacFolderAccess::Shutdown();
    assert(MacFolderAccess::LastFolder().empty());
    if (restoreOnly) {
        // An unusable bookmark must not be reported as an active folder.
        assert(([@{@"folders": @{folder: [NSData data]}, @"last": folder} writeToFile:store atomically:YES]));
        assert(!MacFolderAccess::Restore(directory.UTF8String).empty());
        assert(MacFolderAccess::LastFolder().empty());
        assert([@"invalid plist" writeToFile:store atomically:YES encoding:NSUTF8StringEncoding error:&error]);
        assert(!MacFolderAccess::Restore(directory.UTF8String).empty());
        assert([[NSString stringWithContentsOfFile:store encoding:NSUTF8StringEncoding error:&error] isEqualToString:@"invalid plist"]);
        MacFolderAccess::Shutdown();
        assert([files removeItemAtPath:directory error:&error]);
    }
    std::printf("bookmark_%s=passed (container fixture)\n", restoreOnly ? "restart_restore_and_invalid_data" : "seed_and_restore");
}

static int CheckSelectedFolder(const char* initialDirectory) {
    NSString* config = [NSHomeDirectory() stringByAppendingPathComponent:@"oceanterm-selected-folder-probe"];
    const auto restoreError = MacFolderAccess::Restore(config.UTF8String);
    assert(restoreError.empty());
    NSString* tokenFile = [config stringByAppendingPathComponent:@"test-filename.txt"];
    if (initialDirectory) {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
        [NSApp activateIgnoringOtherApps:YES];
        std::string selected, error;
        const auto result = MacFolderAccess::Choose("OceanTerm：请选择用于验证授权的测试文件夹",
                                                   initialDirectory, selected, error);
        if (result == MacFolderAccess::Selection::Cancelled) return 2;
        if (result == MacFolderAccess::Selection::Failed) {
            std::fprintf(stderr, "Folder selection failed: %s\n", error.c_str());
            return 1;
        }
        NSString* token = [NSString stringWithFormat:@".oceanterm-access-test-%@.txt", [NSUUID UUID].UUIDString];
        NSString* path = [@(selected.c_str()) stringByAppendingPathComponent:token];
        int file = open(path.fileSystemRepresentation, O_CREAT | O_EXCL | O_WRONLY, 0600);
        assert(file >= 0);
        assert(write(file, "bookmark restart probe", 22) == 22);
        close(file);
        assert([token writeToFile:tokenFile atomically:YES encoding:NSUTF8StringEncoding error:nil]);
        MacFolderAccess::Shutdown();
        std::puts("Native folder selection and bookmark save: PASS");
    } else {
        assert(!MacFolderAccess::LastFolder().empty());
        NSString* token = [NSString stringWithContentsOfFile:tokenFile encoding:NSUTF8StringEncoding error:nil];
        assert(token);
        NSString* path = [@(MacFolderAccess::LastFolder().c_str()) stringByAppendingPathComponent:token];
        NSString* data = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
        assert([data isEqualToString:@"bookmark restart probe"]);
        assert(unlink(path.fileSystemRepresentation) == 0);
        assert([[NSFileManager defaultManager] removeItemAtPath:config error:nil]);
        MacFolderAccess::Shutdown();
        std::puts("External folder access after process restart and test-file cleanup: PASS");
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 2 && (std::string(argv[1]) == "--choose-folder" || std::string(argv[1]) == "--verify-folder")) {
        @autoreleasepool {
            assert(MacFolderAccess::IsSandboxed());
            return CheckSelectedFolder(argc == 3 ? argv[2] : nullptr);
        }
    }
    if (argc == 2) {
        @autoreleasepool {
            assert(MacFolderAccess::IsSandboxed());
            CheckBookmarks(std::string(argv[1]) == "--bookmark-restore");
            return 0;
        }
    }
    if (argc != 3) {
        std::fprintf(stderr, "Usage: SandboxProbe <outside-container-fixture> <loopback-port>\n");
        return 2;
    }
    @autoreleasepool {
        SecTaskRef task = SecTaskCreateFromSelf(nullptr);
        CFTypeRef sandbox = SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.security.app-sandbox"), nullptr);
        const bool sandboxed = sandbox && CFEqual(sandbox, kCFBooleanTrue);
        std::printf("app_sandbox=%s\n", sandboxed ? "true" : "false");
        if (sandbox) CFRelease(sandbox);
        CFRelease(task);

        NSString* path = [NSHomeDirectory() stringByAppendingPathComponent:
            [NSString stringWithFormat:@"oceanterm-probe-%d.txt", getpid()]];
        const int container = open(path.fileSystemRepresentation, O_CREAT | O_EXCL | O_WRONLY, 0600);
        const bool containerWritable = container >= 0;
        std::printf("container_write=%s errno=%d\n", containerWritable ? "allowed" : "denied",
                    containerWritable ? 0 : errno);
        if (container >= 0) {
            close(container);
            unlink(path.fileSystemRepresentation);
        }
        const int external = open(argv[1], O_RDONLY);
        const bool externalReadable = external >= 0;
        std::printf("unselected_file_read=%s errno=%d\n", externalReadable ? "allowed" : "denied",
                    externalReadable ? 0 : errno);
        if (external >= 0) close(external);

        const int socketFd = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<uint16_t>(std::stoi(argv[2])));
        const bool network = socketFd >= 0 &&
            connect(socketFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
        std::printf("outbound_tcp=%s errno=%d\n", network ? "allowed" : "denied", network ? 0 : errno);
        if (socketFd >= 0) close(socketFd);

        // A new item under a test-only service; never opens OceanTerm's vault.
        NSString* account = [[NSUUID UUID] UUIDString];
        NSDictionary* query = @{
            (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
            (__bridge id)kSecAttrService: @"com.oceanterm.app.sandbox-probe",
            (__bridge id)kSecAttrAccount: account
        };
        NSMutableDictionary* item = [query mutableCopy];
        item[(__bridge id)kSecValueData] = [@"probe" dataUsingEncoding:NSUTF8StringEncoding];
        OSStatus added = SecItemAdd((__bridge CFDictionaryRef)item, nullptr);
        NSMutableDictionary* lookup = [query mutableCopy];
        lookup[(__bridge id)kSecReturnData] = @YES;
        CFTypeRef result = nullptr;
        OSStatus loaded = SecItemCopyMatching((__bridge CFDictionaryRef)lookup, &result);
        if (result) CFRelease(result);
        OSStatus removed = SecItemDelete((__bridge CFDictionaryRef)query);
        const bool keychain = added == errSecSuccess && loaded == errSecSuccess && removed == errSecSuccess;
        std::printf("keychain_add=%d read=%d delete=%d\n", (int)added, (int)loaded, (int)removed);

        bool shellResponded = false;
        bool shellAccessMatches = false;
        {
            setenv("OTERM_SANDBOX_PROBE_FILE", argv[1], 1);
            LocalTerminalManager terminal;
            const bool started = terminal.Start("/bin/sh");
            std::printf("pty_start=%s errno=%d\n", started ? "allowed" : "denied", started ? 0 : errno);
            if (started) {
                const char* command =
                    "printf 'SHELL_%s\\n' OK; "
                    "if /bin/cat \"$OTERM_SANDBOX_PROBE_FILE\" >/dev/null 2>&1; "
                    "then printf 'FILE_%s\\n' ALLOWED; else printf 'FILE_%s\\n' DENIED; fi\n";
                terminal.Write(command, std::strlen(command));
                std::string output;
                for (int i = 0; i < 50; ++i) {
                    char buffer[4096];
                    int count = terminal.Read(buffer, sizeof(buffer));
                    if (count > 0) output.append(buffer, count);
                    shellResponded = output.find("SHELL_OK") != std::string::npos;
                    shellAccessMatches = output.find(sandboxed ? "FILE_DENIED" : "FILE_ALLOWED") != std::string::npos;
                    if (shellResponded && shellAccessMatches) break;
                    usleep(100000);
                }
                std::printf("shell_command=%s\n", shellResponded ? "passed" : "failed");
                std::printf("shell_file_access=%s\n", shellAccessMatches ? "matches_parent" : "unexpected");
            }
        }
        while (waitpid(-1, nullptr, WNOHANG) > 0) {}
        std::fflush(stdout);
        // A restricted PTY is a diagnostic finding, not a harness failure.
        // The fixture must be readable in the control run and denied in sandbox.
        return containerWritable && network && keychain &&
            (sandboxed ? !externalReadable : externalReadable && shellResponded && shellAccessMatches)
            && (!shellResponded || shellAccessMatches) ? 0 : 1;
    }
}
