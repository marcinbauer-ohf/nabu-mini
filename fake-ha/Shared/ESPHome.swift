// The device side of Home Assistant's ESPHome integration: a Noise-encrypted ESPHome native API client
// that speaks just enough protobuf for the voice assistant. Message ids and field numbers are from
// esphome/components/api/api_pb2.h (ESPHome 2026.9); the Noise framing follows aioesphomeapi.
import CryptoKit
import Foundation
import Network

enum Msg {
  static let helloRequest = 1, helloResponse = 2, disconnectRequest = 5, disconnectResponse = 6
  static let pingRequest = 7, pingResponse = 8, listEntities = 11, subscribeStates = 20
  static let getTimeRequest = 36, getTimeResponse = 37, listEntitiesService = 41, executeService = 42
  static let listEntitiesSwitch = 17, switchState = 26, switchCommand = 33, listEntitiesButton = 61, buttonCommand = 62
  static let listEntitiesDone = 19
  static let subscribeHomeassistantServices = 34, homeassistantAction = 35  // the device's HA actions and events
  static let subscribeVoiceAssistant = 89, voiceAssistantRequest = 90, voiceAssistantResponse = 91
  static let voiceAssistantEvent = 92, voiceAssistantAudio = 106
}

// MARK: - Protobuf, only the wire types these messages use

struct PB {
  var data = Data()

  mutating func varint(_ v: UInt64) {
    var v = v
    while v >= 0x80 { data.append(UInt8(v & 0x7f) | 0x80); v >>= 7 }
    data.append(UInt8(v))
  }
  mutating func uint(_ field: Int, _ v: UInt64) {
    guard v != 0 else { return }
    varint(UInt64(field << 3)); varint(v)
  }
  mutating func bytes(_ field: Int, _ v: Data) {
    varint(UInt64(field << 3 | 2)); varint(UInt64(v.count)); data.append(v)
  }
  mutating func string(_ field: Int, _ v: String) { bytes(field, Data(v.utf8)) }
  mutating func fixed32(_ field: Int, _ v: UInt32) {
    varint(UInt64(field << 3 | 5))
    withUnsafeBytes(of: v.littleEndian) { data.append(contentsOf: $0) }
  }

  struct Fields {
    var ints = [Int: UInt64](), blobs = [Int: Data](), fixed32 = [Int: UInt32]()
    var repeated = [Int: [Data]]()  // every length-delimited value, for repeated sub-messages
  }

  /// Top-level fields of a message (for single fields the last one wins).
  static func parse(_ d: Data) -> Fields {
    let b = [UInt8](d)
    var i = 0, f = Fields()
    func varint() -> UInt64? {
      var v: UInt64 = 0, shift: UInt64 = 0
      while i < b.count, shift < 64 {
        let c = b[i]; i += 1
        v |= UInt64(c & 0x7f) << shift
        if c < 0x80 { return v }
        shift += 7
      }
      return nil
    }
    while i < b.count, let key = varint() {
      let field = Int(key >> 3)
      switch key & 7 {
      case 0: guard let v = varint() else { return f }; f.ints[field] = v
      case 2:
        guard let n = varint(), n <= UInt64(b.count - i) else { return f }
        let v = Data(b[i..<i + Int(n)]); i += Int(n)
        f.blobs[field] = v
        f.repeated[field, default: []].append(v)
      case 5:
        guard i + 4 <= b.count else { return f }
        f.fixed32[field] = UInt32(b[i]) | UInt32(b[i + 1]) << 8 | UInt32(b[i + 2]) << 16 | UInt32(b[i + 3]) << 24
        i += 4
      case 1: i += 8
      default: return f
      }
    }
    return f
  }
}

// MARK: - Noise_NNpsk0_25519_ChaChaPoly_SHA256, initiator side

struct NoiseError: Error, CustomStringConvertible { let description: String }

enum Noise {
  static func nonce(_ n: UInt64) throws -> ChaChaPoly.Nonce {
    var d = Data(count: 4)
    withUnsafeBytes(of: n.littleEndian) { d.append(contentsOf: $0) }
    return try ChaChaPoly.Nonce(data: d)
  }
  static func seal(_ p: Data, _ k: SymmetricKey, _ n: UInt64, ad: Data) throws -> Data {
    let box = try ChaChaPoly.seal(p, using: k, nonce: nonce(n), authenticating: ad)
    return box.ciphertext + box.tag
  }
  static func open(_ c: Data, _ k: SymmetricKey, _ n: UInt64, ad: Data) throws -> Data {
    let c = Data(c)
    guard c.count >= 16 else { throw NoiseError(description: "frame too short") }
    let box = try ChaChaPoly.SealedBox(nonce: nonce(n), ciphertext: c.dropLast(16), tag: c.suffix(16))
    return try ChaChaPoly.open(box, using: k, authenticating: ad)
  }
  /// Noise's HKDF: HMAC chain keyed by the chaining key.
  static func hkdf(_ ck: Data, _ ikm: Data, _ count: Int) -> [Data] {
    let temp = SymmetricKey(data: Data(HMAC<SHA256>.authenticationCode(for: ikm, using: SymmetricKey(data: ck))))
    var out = [Data](), prev = Data()
    for i in 1...count {
      prev = Data(HMAC<SHA256>.authenticationCode(for: prev + [UInt8(i)], using: temp))
      out.append(prev)
    }
    return out
  }
}

struct CipherState {
  let key: SymmetricKey
  var n: UInt64 = 0
  init(_ key: Data) { self.key = SymmetricKey(data: key) }
  mutating func seal(_ p: Data) throws -> Data { defer { n += 1 }; return try Noise.seal(p, key, n, ad: Data()) }
  mutating func open(_ c: Data) throws -> Data { defer { n += 1 }; return try Noise.open(c, key, n, ad: Data()) }
}

struct NoiseHandshake {
  private var h: Data, ck: Data, k: SymmetricKey?, n: UInt64 = 0
  private let e = Curve25519.KeyAgreement.PrivateKey()

  init(psk: Data) {
    h = Data(SHA256.hash(data: Data("Noise_NNpsk0_25519_ChaChaPoly_SHA256".utf8)))  // 36 bytes > 32: hashed
    ck = h
    mixHash(Data("NoiseAPIInit\0\0".utf8))
    mixKeyAndHash(psk)
  }

  private mutating func mixHash(_ d: Data) { h = Data(SHA256.hash(data: h + d)) }
  private mutating func mixKey(_ ikm: Data) {
    let o = Noise.hkdf(ck, ikm, 2); ck = o[0]; k = SymmetricKey(data: o[1]); n = 0
  }
  private mutating func mixKeyAndHash(_ ikm: Data) {
    let o = Noise.hkdf(ck, ikm, 3); ck = o[0]; mixHash(o[1]); k = SymmetricKey(data: o[2]); n = 0
  }

  /// -> psk, e (empty payload): our ephemeral key plus a 16-byte tag.
  mutating func writeMessage1() throws -> Data {
    let pub = e.publicKey.rawRepresentation
    mixHash(pub); mixKey(pub)  // psk handshakes also mix e into the key
    let c = try Noise.seal(Data(), k!, n, ad: h); n += 1
    mixHash(c)
    return pub + c
  }

  /// <- e, ee (empty payload). Returns the transport ciphers (send, receive).
  mutating func readMessage2(_ m: Data) throws -> (CipherState, CipherState) {
    let m = Data(m)
    guard m.count == 48 else { throw NoiseError(description: "handshake reply is \(m.count) bytes, expected 48") }
    let re = m.prefix(32)
    mixHash(re); mixKey(re)
    let dh = try e.sharedSecretFromKeyAgreement(with: .init(rawRepresentation: re)).withUnsafeBytes { Data($0) }
    mixKey(dh)
    let c = m.suffix(16)
    _ = try Noise.open(c, k!, n, ad: h); n += 1
    mixHash(c)
    let o = Noise.hkdf(ck, Data(), 2)
    return (CipherState(o[0]), CipherState(o[1]))
  }
}

// MARK: - Connection

@MainActor final class ESPHomeClient {
  var onReady: (() -> Void)?
  var onMessage: ((Int, Data) -> Void)?
  var onClose: ((String) -> Void)?
  private(set) var deviceName = ""

  private let conn: NWConnection
  private var handshake: NoiseHandshake
  private var tx: CipherState?, rx: CipherState?
  private var buf = Data()
  private var gotServerHello = false, closed = false

  init(host: String, key: String) throws {
    guard let psk = Data(base64Encoded: key.trimmingCharacters(in: .whitespacesAndNewlines)), psk.count == 32 else {
      throw NoiseError(description: "encryption key must be the 32-byte base64 api_encryption_key")
    }
    handshake = NoiseHandshake(psk: psk)
    conn = NWConnection(host: NWEndpoint.Host(host), port: 6053, using: .tcp)
  }

  /// Our address as the device sees it, for URLs it must fetch from us.
  var localHost: String? {
    guard case .hostPort(let host, _) = conn.currentPath?.localEndpoint else { return nil }
    let s = "\(host)".split(separator: "%").first.map(String.init) ?? ""
    return s.contains(":") ? "[\(s)]" : s
  }

  func start() {
    conn.stateUpdateHandler = { [weak self] state in
      MainActor.assumeIsolated {
        switch state {
        case .ready: self?.sendHandshake()
        case .failed(let e), .waiting(let e): self?.close("connection failed: \(e)")
        default: break
        }
      }
    }
    conn.start(queue: .main)
    receive()
  }

  func close(_ why: String) {
    guard !closed else { return }
    closed = true
    conn.cancel()
    onClose?(why)
  }

  func send(_ type: Int, _ payload: Data = Data()) {
    guard tx != nil, !closed else { return }
    let plain = Data([UInt8(type >> 8), UInt8(type & 0xff), UInt8(payload.count >> 8), UInt8(payload.count & 0xff)]) + payload
    guard let c = try? tx!.seal(plain) else { return }
    conn.send(content: Data([1, UInt8(c.count >> 8), UInt8(c.count & 0xff)]) + c, completion: .idempotent)
  }

  private func sendHandshake() {
    guard let m = try? handshake.writeMessage1() else { return close("handshake setup failed") }
    let n = m.count + 1
    // Empty client hello, then the handshake frame (0x00 = ok marker before the Noise message).
    conn.send(content: Data([1, 0, 0, 1, UInt8(n >> 8), UInt8(n & 0xff), 0]) + m, completion: .idempotent)
  }

  private func receive() {
    conn.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, done, error in
      MainActor.assumeIsolated {
        guard let self, !self.closed else { return }
        if let data { self.buf.append(data); self.drain() }
        if done || error != nil { self.close("device closed the connection") } else { self.receive() }
      }
    }
  }

  private func drain() {
    while buf.count >= 3, !closed {
      let b = [UInt8](buf.prefix(3))
      guard b[0] == 1 else { return close("not a Noise API frame (is encryption on?)") }
      let len = Int(b[1]) << 8 | Int(b[2])
      guard buf.count >= 3 + len else { return }
      let frame = Data(buf.dropFirst(3).prefix(len))
      buf = Data(buf.dropFirst(3 + len))
      handle(frame)
    }
  }

  private func handle(_ frame: Data) {
    if !gotServerHello {  // 0x01 (chosen protocol), name\0, mac\0
      gotServerHello = true
      guard frame.first == 1 else { return close("device offered an unknown protocol") }
      deviceName = String(decoding: frame.dropFirst().prefix { $0 != 0 }, as: UTF8.self)
      return
    }
    if tx == nil {
      guard frame.first == 0 else {
        return close("handshake rejected: \(String(decoding: frame.dropFirst(), as: UTF8.self))")
      }
      do { (tx, rx) = try handshake.readMessage2(frame.dropFirst()) } catch {
        return close("handshake failed, wrong encryption key? (\(error))")
      }
      onReady?()
      return
    }
    guard let p = try? rx?.open(frame), p.count >= 4 else { return close("could not decrypt a frame") }
    let b = [UInt8](p.prefix(4))
    let type = Int(b[0]) << 8 | Int(b[1]), len = Int(b[2]) << 8 | Int(b[3])
    onMessage?(type, Data(p.dropFirst(4).prefix(len)))
  }
}
