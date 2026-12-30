import Foundation
import Security

/// Stores the OAuth token in the iOS keychain, with a UserDefaults fallback.
///
/// Ad-hoc signed jailbreak builds normally get working Keychain access, but a
/// few jailbreak/amfid combinations reject the `keychain-access-groups`
/// entitlement. In that case the token still survives app restarts instead of
/// forcing the user to sign in again.
enum TokenStore {
    private static let service = "com.yamusic.cpp.ios"
    private static let account = "oauth-token"
    private static let fallbackKey = "com.yamusic.cpp.ios.oauth-token"

    static func load() -> String? {
        if let token = keychainLoad() { return token }
        return UserDefaults.standard.string(forKey: fallbackKey)
    }

    static func save(_ token: String) {
        clear()
        UserDefaults.standard.set(token, forKey: fallbackKey)
        let attributes: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
            kSecValueData as String: Data(token.utf8),
            kSecAttrAccessible as String: kSecAttrAccessibleAfterFirstUnlock,
        ]
        SecItemAdd(attributes as CFDictionary, nil)
    }

    static func clear() {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
        ]
        SecItemDelete(query as CFDictionary)
        UserDefaults.standard.removeObject(forKey: fallbackKey)
    }

    private static func keychainLoad() -> String? {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne,
        ]
        var result: CFTypeRef?
        guard SecItemCopyMatching(query as CFDictionary, &result) == errSecSuccess,
              let data = result as? Data,
              let token = String(data: data, encoding: .utf8) else { return nil }
        return token
    }
}
