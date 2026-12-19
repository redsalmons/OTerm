#pragma once

#ifdef __APPLE__
#include <string>

// Main-thread API. Grants remain active for the process so queued transfers
// keep access after their dialog closes.
namespace MacFolderAccess {
bool IsSandboxed();
std::string Restore(const std::string& configDirectory);
enum class Selection { Cancelled, Selected, Failed };
Selection Choose(const std::string& title, const std::string& initialDirectory,
                 std::string& selectedDirectory, std::string& error);
std::string LastFolder();
bool IsAccessRoot(const std::string& path);
void Shutdown();
}
#endif
