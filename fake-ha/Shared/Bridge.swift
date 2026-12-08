// Stands in for HA's ESPHome integration: takes the device's voice runs and replays them through a real
// Home Assistant's Assist pipeline over its websocket API (assist_pipeline/run), mapping HA's pipeline
// events back to ESPHome's VoiceAssistantEvent ids, as homeassistant/components/esphome/assist_satellite.py does.
import Foundation
import Network

@MainActor final class Bridge: ObservableObject {
  @Published private(set) var status = "Stopped"
  @Published private(set) var log: [String] = []
  @Published private(set) var running = false
  @Published private(set) var connected = false
  /// What the device reports about itself, so the Controls tab always matches the firmware.
  @Published private(set) var switches: [DeviceEntity] = []
  @Published private(set) var buttons: [DeviceEntity] = []

  var deviceHost = "", deviceKey = "", haURL = "", haToken = ""

  private var esp: ESPHomeClient?
  private let files = FileServer()
  private var run: Task<Void, Never>?
  private var ws: URLSessionWebSocketTask?
  private var sttHandler: UInt8?
  private var pendingAudio: [Data] = []
  private var audioEnded = false
  private var ttsCount = 0
  private var audioBytes = 0
  private var remote: Task<Void, Never>?
  /// The device's API actions (display_face…): key and (argument name, ServiceArgType) in order.
  @Published private(set) var services: [String: (key: UInt32, args: [(String, UInt64)])] = [:]

  init() { files.onServe = { [weak self] n in self?.note("Device: fetched the reply (\(n / 1024) KB)") } }

  func start() {
    running = true
    do { try files.start() } catch { note("TTS file server failed: \(error)") }
    connect()
    remote = Task { await listenForRemote() }
  }

  func stop() {
    running = false
    run?.cancel(); ws?.cancel(); remote?.cancel()
    esp?.close("stopped")
    status = "Stopped"
  }

  private func note(_ s: String) {
    let line = "\(Date().formatted(date: .omitted, time: .standard))  \(s)"
    print(line)
    log.append(line)
    if log.count > 100 { log.removeFirst(log.count - 100) }
  }

  func clearLog() { log.removeAll() }

  // MARK: Device

  private func connect() {
    guard running else { return }
    status = "Connecting to \(deviceHost)…"
    note("Device: connecting to \(deviceHost):6053")
    do {
      let c = try ESPHomeClient(host: deviceHost, key: deviceKey)
      c.onReady = { [weak self, weak c] in
        guard let self, let c else { return }
        var hello = PB()
        hello.string(1, "Fake HA")
        hello.uint(2, 1); hello.uint(3, 16)
        c.send(Msg.helloRequest, hello.data)
        c.send(Msg.listEntities)  // for the actions the dashboard buttons call
        c.send(Msg.subscribeStates)  // the device counts HA as there only with a state subscription
        var sub = PB()
        sub.uint(1, 1); sub.uint(2, 1)  // subscribe, audio over the API
        c.send(Msg.subscribeVoiceAssistant, sub.data)
        c.send(Msg.subscribeHomeassistantServices)  // for the walkie-talkie's event
        self.status = "Connected to \(c.deviceName)"
        self.connected = true
        self.note("Device: encrypted session up with \(c.deviceName), subscribing to voice")
      }
      c.onMessage = { [weak self] type, payload in self?.onDevice(type, payload) }
      c.onClose = { [weak self] why in
        guard let self else { return }
        self.note("Device: \(why)")
        self.connected = false
        self.services = [:]; self.switches = []; self.buttons = []
        self.run?.cancel(); self.ws?.cancel()
        self.status = self.running ? "Reconnecting…" : "Stopped"
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) { MainActor.assumeIsolated { self.connect() } }
      }
      esp = c
      c.start()
    } catch {
      status = "\(error)"
      note("\(error)")
      running = false
    }
  }

  private func onDevice(_ type: Int, _ p: Data) {
    switch type {
    case Msg.helloResponse:
      let f = PB.parse(p)
      let server = f.blobs[3].map { String(decoding: $0, as: UTF8.self) } ?? "?"
      note("Device: hello from \(server), API \(f.ints[1] ?? 0).\(f.ints[2] ?? 0)")
    case Msg.listEntitiesService:
      let f = PB.parse(p)
      guard let name = f.blobs[1].map({ String(decoding: $0, as: UTF8.self) }), let key = f.fixed32[2] else { break }
      let args = (f.repeated[3] ?? []).map { a in
        let af = PB.parse(a)
        return (af.blobs[1].map { String(decoding: $0, as: UTF8.self) } ?? "", af.ints[2] ?? 3)
      }
      services[name] = (key, args)
    case Msg.listEntitiesSwitch, Msg.listEntitiesButton:
      let f = PB.parse(p)
      // disabled_by_default is field 7 on switches, 6 on buttons; such entities are hidden in HA too
      guard let key = f.fixed32[2], f.ints[type == Msg.listEntitiesSwitch ? 7 : 6] != 1 else { break }
      let e = DeviceEntity(key: key, name: f.blobs[3].map { String(decoding: $0, as: UTF8.self) } ?? "?")
      if type == Msg.listEntitiesSwitch { switches.append(e) } else { buttons.append(e) }
    case Msg.listEntitiesDone:
      note("Device: \(services.count) actions, \(switches.count) modes, \(buttons.count) buttons")
    case Msg.switchState:
      let f = PB.parse(p)
      if let key = f.fixed32[1], let i = switches.firstIndex(where: { $0.key == key }) { switches[i].on = f.ints[2] == 1 }
    case Msg.pingRequest:
      esp?.send(Msg.pingResponse)  // not logged: once a minute it buries everything else
    case Msg.getTimeRequest:
      var t = PB(); t.fixed32(1, UInt32(Date().timeIntervalSince1970))
      esp?.send(Msg.getTimeResponse, t.data)
    case Msg.disconnectRequest:
      esp?.send(Msg.disconnectResponse)
      esp?.close("device asked to disconnect")
    case Msg.voiceAssistantRequest:
      let f = PB.parse(p)
      if f.ints[1] == 1 {
        let cid = f.blobs[2].map { String(decoding: $0, as: UTF8.self) }
        let wake = f.blobs[5].map { String(decoding: $0, as: UTF8.self) }
        note("Device: wake word \"\(wake ?? "")\", starting a run")
        startRun(conversationID: cid, wakeWord: wake)
      } else {
        note("Device: run stopped")
        endAudio()
      }
    case Msg.homeassistantAction:  // only the walkie's event is needed; the rest are for automations in HA
      let f = PB.parse(p)
      let str = { (d: Data?) in d.map { String(decoding: $0, as: UTF8.self) } ?? "" }
      var data = [String: String]()
      for kv in f.repeated[2] ?? [] { let m = PB.parse(kv); data[str(m.blobs[1])] = str(m.blobs[2]) }
      if f.ints[5] == 1, str(f.blobs[1]) == "esphome.nabu_mini_walkie", let url = data["url"] {
        if data["ha"] == "1" { note("Walkie: HA got the event from the device and plays the clip itself") }
        else { Task { await walkie(url) } }  // no flag: older firmware, relay anyway
      }
    case Msg.voiceAssistantAudio:
      let f = PB.parse(p)
      if let d = f.blobs[1], !d.isEmpty { audio(d) }
      if f.ints[2] == 1 { endAudio() }
    default: break  // states, logs and the rest aren't needed for voice
    }
  }

  private func event(_ type: Int, _ data: [String: String] = [:]) {
    var m = PB()
    m.uint(1, UInt64(type))
    for (k, v) in data {
      var kv = PB(); kv.string(1, k); kv.string(2, v)
      m.bytes(2, kv.data)
    }
    esp?.send(Msg.voiceAssistantEvent, m.data)
  }

  // MARK: Voice run

  private func startRun(conversationID: String?, wakeWord: String?) {
    run?.cancel(); ws?.cancel()
    sttHandler = nil; pendingAudio = []; audioEnded = false
    esp?.send(Msg.voiceAssistantResponse)  // port 0, no error: stream the mic over this connection
    audioBytes = 0
    run = Task { await relay(conversationID: conversationID, wakeWord: wakeWord) }
  }

  private func audio(_ d: Data) {
    guard let h = sttHandler, let ws else { pendingAudio.append(d); return }
    audioBytes += d.count
    ws.send(.data(Data([h]) + d)) { _ in }
  }

  private func endAudio() {
    guard !audioEnded else { return }
    audioEnded = true
    if let h = sttHandler, let ws {
      ws.send(.data(Data([h]))) { _ in }  // an empty chunk ends the stream
      note(String(format: "HA: sent %.1f s of mic audio", Double(audioBytes) / 32000))
    }
  }

  /// A logged-in websocket to Home Assistant.
  private func openHA() async throws -> URLSessionWebSocketTask {
    guard let base = URL(string: haURL.trimmingCharacters(in: .whitespaces)), base.host != nil,
          var wsURL = URLComponents(url: base.appending(path: "api/websocket"), resolvingAgainstBaseURL: false)
    else { throw NoiseError(description: "Home Assistant URL is not set") }
    wsURL.scheme = base.scheme == "http" ? "ws" : "wss"
    let ws = URLSession.shared.webSocketTask(with: wsURL.url!)
    ws.resume()
    _ = try await receive(ws)  // auth_required
    try await send(ws, ["type": "auth", "access_token": haToken.trimmingCharacters(in: .whitespacesAndNewlines)])
    let auth = try await receive(ws)
    guard auth["type"] as? String == "auth_ok" else {
      ws.cancel()
      throw NoiseError(description: "HA rejected the token (\(auth["message"] as? String ?? "auth failed"))")
    }
    return ws
  }

  // MARK: Walkie-talkie

  /// The device's walkie clip (BOOT held, walkie.h) for HA's walkie automation, which plays it on another speaker.
  /// Only when HA didn't get the event itself (the device says so in `ha`): away (the phone's hotspot) HA can't
  /// reach the device, so the clip goes up to HA's local media and the event is fired in HA with that media id as the url.
  private func walkie(_ deviceURL: String) async {
    do {
      guard let src = URL(string: deviceURL) else { return }
      let (clip, _) = try await URLSession.shared.data(from: src)
      note("Walkie: \(clip.count / 1024) KB clip from the device, uploading to HA")
      let id = try await uploadToHA(clip, name: "nabu_mini_walkie.wav")
      let ws = try await openHA()
      defer { ws.cancel() }
      try await send(ws, ["id": 1, "type": "fire_event", "event_type": "esphome.nabu_mini_walkie",
                          "event_data": ["url": id]])
      let r = try await receive(ws)
      guard r["success"] as? Bool == true else { throw NoiseError(description: "HA refused the event: \(r)") }
      note("Walkie: sent to HA as \(id)")
    } catch {
      note("Walkie failed: \(error)")
    }
  }

  /// Uploads a file to HA's local media (Media > My media; needs an admin token) and returns its media id.
  private func uploadToHA(_ file: Data, name: String) async throws -> String {
    var r = try haRequest("api/media_source/local_source/upload")
    r.httpMethod = "POST"
    let b = "nabu-\(UUID().uuidString)"
    r.setValue("multipart/form-data; boundary=\(b)", forHTTPHeaderField: "Content-Type")
    var body = Data("--\(b)\r\nContent-Disposition: form-data; name=\"media_content_id\"\r\n\r\n".utf8)
    body += Data("media-source://media_source/local/.\r\n--\(b)\r\n".utf8)
    body += Data("Content-Disposition: form-data; name=\"file\"; filename=\"\(name)\"\r\nContent-Type: audio/wav\r\n\r\n".utf8)
    body += file + Data("\r\n--\(b)--\r\n".utf8)
    let (d, resp) = try await URLSession.shared.upload(for: r, from: body)
    let code = (resp as? HTTPURLResponse)?.statusCode ?? 0
    guard code == 200, let id = (try? JSONSerialization.jsonObject(with: d) as? [String: Any])?["media_content_id"] as? String
    else { throw NoiseError(description: "HA media upload failed (\(code), admin token?): \(String(decoding: d, as: UTF8.self))") }
    return id.replacingOccurrences(of: "/./", with: "/")  // HA answers local/./name for the media root
  }

  private func haRequest(_ path: String) throws -> URLRequest {
    guard let base = URL(string: haURL.trimmingCharacters(in: .whitespaces)), base.host != nil else {
      throw NoiseError(description: "Home Assistant URL is not set")
    }
    var r = URLRequest(url: base.appending(path: path))
    r.setValue("Bearer \(haToken.trimmingCharacters(in: .whitespacesAndNewlines))", forHTTPHeaderField: "Authorization")
    return r
  }

  // MARK: Dashboard buttons

  /// The Nabu dashboard's buttons run script.nabu_mini_action, which fires `nabu_mini_remote` while HA can't
  /// reach the device itself; this runs the named device action for it.
  private func listenForRemote() async {
    while !Task.isCancelled {
      do {
        let ws = try await openHA()
        defer { ws.cancel() }
        try await send(ws, ["id": 1, "type": "subscribe_events", "event_type": "nabu_mini_remote"])
        note("HA: listening for dashboard buttons")
        while !Task.isCancelled {
          let m = try await receive(ws)
          guard let ev = m["event"] as? [String: Any], let d = ev["data"] as? [String: Any],
                let command = d["command"] as? String else { continue }
          runAction(command, d["args"] as? [String: Any] ?? [:])
        }
      } catch {
        if Task.isCancelled { return }
        note("HA buttons: \(error), retrying in 10 s")
        try? await Task.sleep(for: .seconds(10))
      }
    }
  }

  func setSwitch(_ e: DeviceEntity, _ on: Bool) {
    var m = PB(); m.fixed32(1, e.key); m.uint(2, on ? 1 : 0)
    note("Controls: \(e.name) \(on ? "on" : "off")")
    esp?.send(Msg.switchCommand, m.data)
  }

  func press(_ e: DeviceEntity) {
    var m = PB(); m.fixed32(1, e.key)
    note("Controls: \(e.name)")
    esp?.send(Msg.buttonCommand, m.data)
  }

  func runAction(_ name: String, _ args: [String: Any] = [:]) {
    guard let s = services[name] else { return note("Device has no action \"\(name)\"") }
    var m = PB()
    m.fixed32(1, s.key)
    for (argName, type) in s.args {
      let v = args[argName]
      let num = (v as? NSNumber)?.doubleValue ?? Double(v as? String ?? "") ?? 0
      var a = PB()
      switch type {
      case 0: a.uint(1, num != 0 || (v as? String) == "true" ? 1 : 0)  // bool
      case 1:  // int, zigzag-encoded
        let i = Int32(clamping: Int(num.rounded()))
        a.uint(5, UInt64(UInt32(bitPattern: (i << 1) ^ (i >> 31))))
      case 2: a.fixed32(3, Float(num).bitPattern)  // float
      default: a.string(4, v.map { "\($0)" } ?? "")  // string
      }
      m.bytes(2, a.data)
    }
    note("Action: \(name) \(args.isEmpty ? "" : "\(args)")")
    esp?.send(Msg.executeService, m.data)
  }

  // MARK: Voice relay

  private func relay(conversationID: String?, wakeWord: String?) async {
    note("HA: connecting")
    let ws: URLSessionWebSocketTask
    do { ws = try await openHA() } catch {
      if !Task.isCancelled { fail("relay-error", "\(error)") }
      return
    }
    self.ws = ws
    defer { ws.cancel(); if self.ws === ws { self.ws = nil } }
    do {
      note("HA: logged in, starting the preferred pipeline")
      var input: [String: Any] = ["sample_rate": 16000]
      if let wakeWord, !wakeWord.isEmpty { input["wake_word_phrase"] = wakeWord }
      var cmd: [String: Any] = ["id": 1, "type": "assist_pipeline/run", "start_stage": "stt", "end_stage": "tts",
                                "input": input, "timeout": 120]  // no pipeline: HA's preferred one
      if let conversationID, !conversationID.isEmpty { cmd["conversation_id"] = conversationID }
      try await send(ws, cmd)
      while !Task.isCancelled {
        let m = try await receive(ws)
        if m["type"] as? String == "result", m["success"] as? Bool == false {
          let e = m["error"] as? [String: Any]
          throw NoiseError(description: "HA refused the run: \(e?["message"] as? String ?? "?")")
        }
        guard let ev = m["event"] as? [String: Any], let t = ev["type"] as? String else { continue }
        if try await pipelineEvent(t, ev["data"] as? [String: Any] ?? [:]) { return }
      }
    } catch {
      if !Task.isCancelled { fail("relay-error", "\(error)") }
    }
  }

  /// Returns true once the run is over.
  private func pipelineEvent(_ t: String, _ d: [String: Any]) async throws -> Bool {
    if !["stt-end", "tts-start", "error"].contains(t) { note("HA: \(t)") }  // those three log their text below
    switch t {
    case "run-start":
      if let r = d["runner_data"] as? [String: Any], let id = r["stt_binary_handler_id"] as? Int {
        sttHandler = UInt8(id)
        pendingAudio.forEach(audio)
        pendingAudio = []
        if audioEnded { audioEnded = false; endAudio() }
      }
      event(1)
    case "stt-start": event(3)
    case "stt-vad-start": event(11)
    case "stt-vad-end": event(12)
    case "stt-end":
      let text = (d["stt_output"] as? [String: Any])?["text"] as? String ?? ""
      note("Heard: \(text)")
      event(4, ["text": text])
    case "intent-start": event(5)
    case "intent-end":
      let o = d["intent_output"] as? [String: Any] ?? [:]
      event(6, ["conversation_id": o["conversation_id"] as? String ?? "",
                "continue_conversation": (o["continue_conversation"] as? Bool ?? false) ? "1" : "0"])
    case "tts-start":
      let text = d["tts_input"] as? String ?? ""
      note("Reply: \(text)")
      event(7, ["text": text])
    case "tts-end":
      // Fetch the reply here and serve it on the local network: the device then needs neither HTTPS
      // nor a route to HA, only to this phone.
      guard let path = (d["tts_output"] as? [String: Any])?["url"] as? String,
            let url = URL(string: path, relativeTo: URL(string: haURL)),
            let host = esp?.localHost else { break }
      let (body, resp) = try await URLSession.shared.data(from: url)
      files.body = body
      files.contentType = resp.mimeType ?? "audio/mpeg"
      ttsCount += 1
      let ext = url.pathExtension.isEmpty ? "mp3" : url.pathExtension
      let local = "http://\(host):\(files.port)/tts\(ttsCount).\(ext)"
      note("HA: reply audio \(body.count / 1024) KB \(files.contentType), serving at \(local)")
      event(8, ["url": local])
    case "error":
      note("HA error: \(d["code"] as? String ?? "") \(d["message"] as? String ?? "")")
      event(0, ["code": d["code"] as? String ?? "error", "message": d["message"] as? String ?? ""])
    case "run-end":
      event(2)
      return true
    default: break  // wake word and intent-progress: not used without streaming TTS
    }
    return false
  }

  private func fail(_ code: String, _ message: String) {
    note("Run failed: \(message)")
    event(0, ["code": code, "message": message])
    event(2)
  }

  private func send(_ ws: URLSessionWebSocketTask, _ obj: [String: Any]) async throws {
    let d = try JSONSerialization.data(withJSONObject: obj)
    try await ws.send(.string(String(decoding: d, as: UTF8.self)))
  }

  private func receive(_ ws: URLSessionWebSocketTask) async throws -> [String: Any] {
    let d: Data
    switch try await ws.receive() {
    case .string(let s): d = Data(s.utf8)
    case .data(let b): d = b
    @unknown default: return [:]
    }
    return try JSONSerialization.jsonObject(with: d) as? [String: Any] ?? [:]
  }
}

/// Serves the latest TTS reply to whoever asks: the device's media player fetches it by URL.
@MainActor final class FileServer {
  var body = Data(), contentType = "audio/mpeg"
  var onServe: ((Int) -> Void)?
  let port: UInt16 = 8090
  private var listener: NWListener?

  func start() throws {
    guard listener == nil else { return }
    let l = try NWListener(using: .tcp, on: NWEndpoint.Port(rawValue: port)!)
    l.newConnectionHandler = { [weak self] c in MainActor.assumeIsolated { self?.serve(c) } }
    l.start(queue: .main)
    listener = l
  }

  private func serve(_ c: NWConnection) {
    c.start(queue: .main)
    c.receive(minimumIncompleteLength: 1, maximumLength: 8192) { [weak self] _, _, _, _ in
      MainActor.assumeIsolated {
        guard let self else { return c.cancel() }
        let head = "HTTP/1.1 200 OK\r\nContent-Type: \(self.contentType)\r\nContent-Length: \(self.body.count)\r\n"
          + "Connection: close\r\n\r\n"
        self.onServe?(self.body.count)
        c.send(content: Data(head.utf8) + self.body, completion: .contentProcessed { _ in c.cancel() })
      }
    }
  }
}

struct DeviceEntity: Identifiable {
  let key: UInt32
  let name: String
  var on = false
  var id: UInt32 { key }
}

/// One of the device's LED faces (see gen_faces.py): a thumbnail frame as x, y, r, g, b runs.
struct DeviceFace {
  let name: String
  let frames: Int
  let pixels: [UInt8]
}
