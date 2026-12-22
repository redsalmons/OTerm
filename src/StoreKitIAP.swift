import Foundation
import StoreKit

// Status codes mirror IapPurchase.h — keep both in sync.
// 0 ok, 1 bad account token, 2 product not found, 3 unverified,
// 4 cancelled, 5 pending, 6 failed, 8 no entitlement, 9 account mismatch.
public typealias IapCallback = @convention(c) (Int32, UInt64, UnsafePointer<CChar>?, UnsafeMutableRawPointer?) -> Void

@MainActor private var transactions: [UInt64: Transaction] = [:]

@_cdecl("oterm_iap_watch")
public func watch(_ product: UnsafePointer<CChar>, _ changed: @escaping @convention(c) () -> Void) {
    let id = String(cString: product)
    Task { @MainActor in
        for await result in Transaction.updates {
            guard case .verified(let tx) = result, tx.productID == id else { continue }
            changed()
        }
    }
}

@_cdecl("oterm_iap_finish")
public func finish(_ id: UInt64) {
    Task { @MainActor in
        await transactions.removeValue(forKey: id)?.finish()
    }
}

@_cdecl("oterm_iap_purchase")
public func otermIapPurchase(_ productId: UnsafePointer<CChar>,
                             _ accountToken: UnsafePointer<CChar>,
                             _ mode: Int32,
                             _ context: UnsafeMutableRawPointer,
                             _ callback: IapCallback) {
    let done: (Int32, UInt64, String?) -> Void = { code, tx, text in
        if let text { text.withCString { callback(code, tx, $0, context) } }
        else { callback(code, tx, nil, context) }
    }
    let token = UUID(uuidString: String(cString: accountToken))
    let id = String(cString: productId)
    Task { @MainActor in
        do {
            if mode == 3 {
                let price = try await Product.products(for: [id]).first?.displayPrice
                return done(0, 0, price)
            }
            guard let token else { return done(1, 0, nil) }
            if mode == 1 { try await AppStore.sync() }
            // Reconcile before buying, including purchases finished by older builds.
            for await item in Transaction.unfinished {
                if case .verified(let tx) = item, tx.productID == id,
                   tx.appAccountToken == token, tx.revocationDate == nil {
                    return deliver(item, id, token, done)
                }
            }
            if let current = await Transaction.currentEntitlement(for: id) {
                return deliver(current, id, token, done)
            }
            if mode != 0 { return done(8, 0, nil) }
            guard let product = try await Product.products(for: [id]).first else {
                return done(2, 0, nil)
            }
            switch try await product.purchase(options: [.appAccountToken(token)]) {
            case .success(let result): deliver(result, id, token, done)
            case .userCancelled: done(4, 0, nil)
            case .pending: done(5, 0, nil)
            @unknown default: done(6, 0, nil)
            }
        } catch {
            done(6, 0, nil)
        }
    }
}

@MainActor private func deliver(_ result: VerificationResult<Transaction>, _ id: String,
                                _ token: UUID, _ done: (Int32, UInt64, String?) -> Void) {
    guard case .verified(let tx) = result, tx.productID == id,
          tx.revocationDate == nil, !tx.isUpgraded else {
        return done(3, 0, nil)
    }
    guard tx.appAccountToken == token else { return done(9, 0, nil) }
    transactions[tx.id] = tx
    done(0, tx.id, result.jwsRepresentation)
}
