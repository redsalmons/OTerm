#include "IapPurchase.h"
#include <memory>

extern "C" void oterm_iap_purchase(const char* productId, const char* accountToken,
                                   void* context, void (*callback)(int, const char*, void*));

std::future<IapResult> StartIapPurchase(const std::string& productId,
                                        const std::string& accountToken) {
    auto ctx = std::make_unique<std::promise<IapResult>>();
    auto result = ctx->get_future();
    oterm_iap_purchase(productId.c_str(), accountToken.c_str(), ctx.release(),
        [](int status, const char* jws, void* raw) {
            std::unique_ptr<std::promise<IapResult>> promise(
                static_cast<std::promise<IapResult>*>(raw));
            promise->set_value({status, jws ? jws : ""});
        });
    return result;
}
