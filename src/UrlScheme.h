#pragma once

class wxTopLevelWindow;

// Custom "oterm://" URL scheme. The OAuth callback's success page
// redirects to it so the browser bounces the user back into the app.
// The URL carries no data — sessions always arrive through the server
// poll; the scheme only activates the window.
namespace UrlScheme {

// Register the scheme with the OS. No-op on macOS — the bundle declares
// it in Info.plist.
void Register();

// When argv holds an "oterm://" URL (the OS launched a second copy to
// deliver it), forward it to the running instance and return true so the
// caller exits. Returns false for normal launches or when no listener
// exists yet.
bool ForwardIfUrl(int argc, char** argv);

// Start the platform listener on the given window. No-op on macOS —
// LaunchServices delivers open-url AppleEvents instead.
void Listen(wxTopLevelWindow* window);

// Bring the main window to the front. Shared by every delivery path.
void Activate();

}
