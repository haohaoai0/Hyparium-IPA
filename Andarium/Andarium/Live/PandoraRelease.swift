// SPDX-License-Identifier: GPL-2.0-or-later

#if HYPARIUM_PANDORA
import CryptoKit
import Foundation

/// This distribution trusts a specific publisher and release. The inner Android
/// manifest retains its original provenance and isolated-disk semantics.
nonisolated enum PandoraRelease {
    static let publisher = "7pSWz1NMcPLNqs0VqQWm/XBdSDVAL0pgrLd1P4yFK4U="
    #if HYPARIUM_PIANO
    static let revision = "2ad14df100a61a091ee6bdb1bc4af0807ea06340f7a81fe624dee7a7b6562e7c"
    private static let format = "hyparium-piano-v1"
    #else
    static let revision = "b8712cc694edb637986d37703faab3f23e043750faee2db9d62c4af38a1ab7a9"
    private static let format = "hyparium-pandora-v1"
    #endif
    private static let disk = "guest/system.img"
    private static let files = ["release-manifest.json", "boot/kernel-command-line.txt",
                                "guest/partition-layout.json", disk]

    private struct Manifest: Decodable {
        let format: String
        let files: [String: String]
    }

    enum Failure: Error { case invalidRelease, damagedFile(String) }

    private static func digest(_ data: SHA256.Digest) -> String {
        data.map { String(format: "%02x", $0) }.joined()
    }

    private static func regular(_ url: URL) throws {
        let values = try url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
        guard values.isRegularFile == true, values.isSymbolicLink != true else { throw Failure.invalidRelease }
    }

    /// Check the metadata before interpreting it. Stream the full disk on a
    /// worker before any boot prepares or modifies a data volume.
    static func verify(_ folder: URL, includingDisk: Bool) throws {
        let manifest = folder.appendingPathComponent("Pandora.json")
        let signature = folder.appendingPathComponent("Pandora.sig")
        try regular(manifest)
        try regular(signature)
        let data = try Data(contentsOf: manifest)
        let encoded = try String(contentsOf: signature, encoding: .utf8)
        guard let bytes = Data(base64Encoded: publisher),
            let sig = Data(base64Encoded: encoded.trimmingCharacters(in: .newlines)),
            try Curve25519.Signing.PublicKey(rawRepresentation: bytes).isValidSignature(sig, for: data),
            digest(SHA256.hash(data: data)) == revision
        else { throw Failure.invalidRelease }
        let release = try JSONDecoder().decode(Manifest.self, from: data)
        guard release.format == format, Set(release.files.keys) == Set(files)
        else { throw Failure.invalidRelease }
        for name in files {
            let url = folder.appendingPathComponent(name)
            try regular(url)
            if name == disk && !includingDisk { continue }
            let handle = try FileHandle(forReadingFrom: url)
            defer { try? handle.close() }
            var hash = SHA256()
            while let block = try autoreleasepool(invoking: { try handle.read(upToCount: 4 << 20) }),
                !block.isEmpty
            {
                hash.update(data: block)
            }
            guard digest(hash.finalize()) == release.files[name] else { throw Failure.damagedFile(name) }
        }
    }
}

#if os(macOS) && PANDORA_CHECK
@main
struct VerifyPandora {
    static func main() {
        do {
            guard CommandLine.arguments.count == 2 else { exit(2) }
            try PandoraRelease.verify(URL(fileURLWithPath: CommandLine.arguments[1]), includingDisk: true)
            print("Hyparium Ed25519 signature and all four file digests verified")
        } catch {
            print("error: HyperOS verification failed (\(error))")
            exit(1)
        }
    }
}
#endif
#endif
