#include "AppleSignIn.h"
#import <AuthenticationServices/AuthenticationServices.h>
#import <Security/SecTask.h>

bool CanSignInWithApple() {
    SecTaskRef task = SecTaskCreateFromSelf(nullptr);
    if (!task) return false;
    NSArray* modes = CFBridgingRelease(SecTaskCopyValueForEntitlement(
        task, CFSTR("com.apple.developer.applesignin"), nullptr));
    CFRelease(task);
    return [modes containsObject:@"Default"];
}

@interface OTAppleLogin : NSObject <ASAuthorizationControllerDelegate,
                                    ASAuthorizationControllerPresentationContextProviding> {
@public
    std::function<void(std::string)> callback;
}
@property(nonatomic, weak) NSWindow* window;
@property(nonatomic, strong) ASAuthorizationController* controller;
@end

// Both controller delegate references are weak.
static OTAppleLogin* activeLogin;

@implementation OTAppleLogin
- (ASPresentationAnchor)presentationAnchorForAuthorizationController:(ASAuthorizationController*)controller {
    return self.window;
}
- (void)finish:(NSData*)token {
    auto complete = std::move(callback);
    activeLogin = nil;
    complete(token.length ? std::string((const char*)token.bytes, token.length) : "");
}
- (void)authorizationController:(ASAuthorizationController*)controller
    didCompleteWithAuthorization:(ASAuthorization*)authorization {
    ASAuthorizationAppleIDCredential* credential = (ASAuthorizationAppleIDCredential*)authorization.credential;
    [self finish:credential.identityToken];
}
- (void)authorizationController:(ASAuthorizationController*)controller didCompleteWithError:(NSError*)error {
    [self finish:nil];
}
@end

void SignInWithApple(void* view, std::function<void(std::string)> complete) {
    if (activeLogin) return complete("");
    ASAuthorizationAppleIDRequest* request = [[ASAuthorizationAppleIDProvider new] createRequest];
    request.requestedScopes = @[ASAuthorizationScopeEmail];
    activeLogin = [OTAppleLogin new];
    activeLogin->callback = std::move(complete);
    activeLogin.window = [(__bridge NSView*)view window];
    activeLogin.controller = [[ASAuthorizationController alloc] initWithAuthorizationRequests:@[request]];
    activeLogin.controller.delegate = activeLogin;
    activeLogin.controller.presentationContextProvider = activeLogin;
    [activeLogin.controller performRequests];
}
