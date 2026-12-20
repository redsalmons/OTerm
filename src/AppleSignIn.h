#pragma once

#include <functional>
#include <string>

bool CanSignInWithApple();
void SignInWithApple(void* view, std::function<void(std::string)> complete);
