// SPDX-License-Identifier: GPL-2.0-or-later

import CryptoKit
import Foundation
import Security

// Offline publisher only. Never put the signing key in a checkout or an app.
let query: [String: Any] = [
    kSecClass as String: kSecClassGenericPassword,
    kSecAttrService as String: "Hyparium Image Signing",
    kSecAttrAccount as String: "Pandora Ed25519 v1",
]
func check(_ status: OSStatus) throws {
    guard status == errSecSuccess else { throw NSError(domain: NSOSStatusErrorDomain, code: Int(status)) }
}
let arguments = CommandLine.arguments
if arguments.count == 2 && arguments[1] == "init" {
    let key = Curve25519.Signing.PrivateKey()
    var item = query
    item[kSecValueData as String] = key.rawRepresentation
    item[kSecAttrAccessible as String] = kSecAttrAccessibleWhenUnlockedThisDeviceOnly
    try check(SecItemAdd(item as CFDictionary, nil))
    print(key.publicKey.rawRepresentation.base64EncodedString())
} else if arguments.count == 4 && arguments[1] == "sign" {
    var request = query
    request[kSecReturnData as String] = true
    var result: CFTypeRef?
    try check(SecItemCopyMatching(request as CFDictionary, &result))
    guard let data = result as? Data else { exit(1) }
    let key = try Curve25519.Signing.PrivateKey(rawRepresentation: data)
    let manifest = try Data(contentsOf: URL(fileURLWithPath: arguments[2]))
    let signature = try key.signature(for: manifest)
    guard key.publicKey.isValidSignature(signature, for: manifest) else { exit(1) }
    try signature.write(to: URL(fileURLWithPath: arguments[3]), options: .withoutOverwriting)
    print(key.publicKey.rawRepresentation.base64EncodedString())
} else {
    print("sign-pandora init | sign-pandora sign manifest output")
    exit(2)
}
