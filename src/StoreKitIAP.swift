import Foundation
import StoreKit

// Status codes mirror IapPurchase.h — keep both in sync.
// 0 ok, 1 bad account token, 2 product not found, 3 unverified,
// 4 cancelled, 5 pending (Ask to Buy / SCA), 6 failed, 7 needs macOS 12+
public typealias IapCallback = @convention(c) (Int32, UnsafePointer<CChar>?, UnsafeMutableRawPointer?) -> Void

@_cdecl("oterm_iap_purchase")
public func otermIapPurchase(_ productId: UnsafePointer<CChar>,
                             _ accountToken: UnsafePointer<CChar>,
                             _ context: UnsafeMutableRawPointer,
                             _ callback: IapCallback) {
    let done: (Int32, String?) -> Void = { code, jws in
        if let jws { jws.withCString { callback(code, $0, context) } }
        else { callback(code, nil, context) }
    }
    guard let token = UUID(uuidString: String(cString: accountToken)) else { return done(1, nil) }
    let id = String(cString: productId)
    if #available(macOS 12.0, *) {
        Task { await purchase(id, token, done) }
    } else {
        done(7, nil)
    }
}

@available(macOS 12.0, *)
private func purchase(_ productId: String, _ token: UUID,
                      _ done: @escaping (Int32, String?) -> Void) async {
    do {
        guard let product = try await Product.products(for: [productId]).first else {
            return done(2, nil)
        }
        switch try await product.purchase(options: [.appAccountToken(token)]) {
        case .success(let result):
            switch result {
            case .verified(let transaction):
                let jws = result.jwsRepresentation
                await transaction.finish()
                done(0, jws)
            case .unverified:
                done(3, nil)
            }
        case .userCancelled:
            done(4, nil)
        case .pending:
            done(5, nil)
        @unknown default:
            done(6, nil)
        }
    } catch {
        done(6, nil)
    }
}
