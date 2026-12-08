import SwiftUI

@main struct FakeHAApp: App {
  @StateObject private var bridge = Bridge()
  var body: some Scene {
    WindowGroup {
      TabView {
        SettingsView(bridge: bridge).tabItem { Label("Settings", systemImage: "gearshape") }
        ControlsView(bridge: bridge).tabItem { Label("Controls", systemImage: "face.smiling") }
      }
      .overlay(alignment: .top) {
        if bridge.connected {
          Label("Nabu connected", systemImage: "circle.fill")
            .font(.caption.weight(.semibold))
            .labelStyle(DotLabel())
            .padding(.horizontal, 10).padding(.vertical, 4)
            .background(.green.opacity(0.15), in: Capsule())
            .foregroundStyle(.green)
            .transition(.opacity)
        }
      }
      .animation(.default, value: bridge.connected)
      // iOS cuts the network off for apps in the background: keep this one on screen.
      .onAppear { UIApplication.shared.isIdleTimerDisabled = true }
    }
  }
}

/// A small dot before the text instead of a full-size symbol.
struct DotLabel: LabelStyle {
  func makeBody(configuration: Configuration) -> some View {
    HStack(spacing: 5) { configuration.icon.font(.system(size: 7)); configuration.title }
  }
}

struct SettingsView: View {
  @ObservedObject var bridge: Bridge
  @AppStorage("deviceHost") private var host = "nabu-amoled.local"
  @AppStorage("deviceKey") private var key = ""
  @AppStorage("haURL") private var haURL = ""
  @AppStorage("haToken") private var token = ""

  var body: some View {
    NavigationStack {
      Form {
        Section("Nabu Mini") {
          TextField("Host or IP", text: $host)
          SecureField("api_encryption_key", text: $key)
        }
        Section("Home Assistant") {
          TextField("https://….ui.nabu.casa", text: $haURL).keyboardType(.URL)
          SecureField("Long-lived access token", text: $token)
        }
        .autocorrectionDisabled()
        Section {
          Button(bridge.running ? "Stop" : "Start") {
            if bridge.running { bridge.stop() } else {
              bridge.deviceHost = host; bridge.deviceKey = key; bridge.haURL = haURL; bridge.haToken = token
              bridge.start()
            }
          }
          Text(bridge.status).foregroundStyle(.secondary)
        }
        Section {
          ForEach(Array(bridge.log.reversed().enumerated()), id: \.offset) { _, line in
            Text(line).font(.caption.monospaced())
          }
        } header: {
          HStack {
            Text("Log (last 100)")
            Spacer()
            Button("Clear") { bridge.clearLog() }.disabled(bridge.log.isEmpty)
          }
        }
      }
      .textInputAutocapitalization(.never)
      .navigationTitle("Mini Home Assistant")
    }
  }
}

/// Everything here comes from the device itself (its actions, switches and buttons) or from the firmware's
/// face table (gen_faces.py), so a firmware change shows up without touching this view.
struct ControlsView: View {
  @ObservedObject var bridge: Bridge
  @State private var message = ""
  @State private var color = Color.white
  @State private var confirm: DeviceEntity?

  private let grid = [GridItem(.adaptive(minimum: 76), spacing: 10)]
  /// Device actions that need arguments get their own controls below; the rest become plain buttons.
  private var simpleActions: [String] {
    bridge.services.filter { $0.value.args.isEmpty }.keys.sorted()
  }

  var body: some View {
    NavigationStack {
      Group {
        if bridge.connected { controls } else {
          ContentUnavailableView("Not connected", systemImage: "wifi.slash",
                                 description: Text("Start the bridge in Settings to control the Nabu Mini."))
        }
      }
      .navigationTitle("Controls")
    }
  }

  private var controls: some View {
    List {
      if bridge.services["display_face"] != nil {
        faceSection("Faces", deviceFaces.filter { $0.frames <= 2 && !$0.name.hasPrefix("claude_") })
        faceSection("Animations", deviceFaces.filter { $0.frames > 2 })
        faceSection("Claude", deviceFaces.filter { $0.name.hasPrefix("claude_") })
      }
      if bridge.services["display_text"] != nil {
        Section("Text") {
          HStack {
            TextField("Message", text: $message)
            Button("Show") { bridge.runAction("display_text", ["message": message]) }.disabled(message.isEmpty)
          }
        }
      }
      if bridge.services["display_solid"] != nil {
        Section("Color") {
          HStack {
            ColorPicker("Solid color", selection: $color, supportsOpacity: false)
            Button("Show") {
              var r: CGFloat = 0, g: CGFloat = 0, b: CGFloat = 0
              UIColor(color).getRed(&r, green: &g, blue: &b, alpha: nil)
              bridge.runAction("display_solid", ["r": Int(r * 255), "g": Int(g * 255), "b": Int(b * 255)])
            }
          }
        }
      }
      if !simpleActions.isEmpty {
        Section("Display") {
          LazyVGrid(columns: [GridItem(.adaptive(minimum: 110))], spacing: 10) {
            ForEach(simpleActions, id: \.self) { name in
              Button(pretty(name)) { bridge.runAction(name) }
                .buttonStyle(.bordered).frame(maxWidth: .infinity)
            }
          }
          .padding(.vertical, 4)
        }
      }
      if !bridge.switches.isEmpty {
        Section("Modes") {
          ForEach(bridge.switches) { s in
            Toggle(s.name, isOn: Binding(get: { s.on }, set: { bridge.setSwitch(s, $0) }))
          }
        }
      }
      if !bridge.buttons.isEmpty {
        Section("Device") {
          ForEach(bridge.buttons) { b in
            Button(b.name, role: risky(b) ? .destructive : nil) {
              if risky(b) { confirm = b } else { bridge.press(b) }
            }
          }
        }
      }
    }
    .confirmationDialog(confirm?.name ?? "", isPresented: Binding(get: { confirm != nil }, set: { if !$0 { confirm = nil } }),
                        titleVisibility: .visible) {
      Button(confirm?.name ?? "", role: .destructive) { if let c = confirm { bridge.press(c) } }
    }
  }

  @ViewBuilder private func faceSection(_ title: String, _ faces: [DeviceFace]) -> some View {
    if !faces.isEmpty {
      Section(title) {
        LazyVGrid(columns: grid, spacing: 12) {
          ForEach(faces, id: \.name) { face in
            Button { bridge.runAction("display_face", ["name": face.name]) } label: {
              VStack(spacing: 4) {
                FaceThumbnail(face: face)
                Text(pretty(face.name.replacingOccurrences(of: "claude_", with: "")))
                  .font(.caption2).lineLimit(1).foregroundStyle(.primary)
              }
            }
            .buttonStyle(.plain)
          }
        }
        .padding(.vertical, 4)
      }
    }
  }

  private func pretty(_ name: String) -> String {
    name.replacingOccurrences(of: "display_", with: "").replacingOccurrences(of: "_", with: " ").capitalized
  }

  private func risky(_ b: DeviceEntity) -> Bool {
    let n = b.name.lowercased()
    return n.contains("restart") || n.contains("power")
  }
}

/// The face's dots as the AMOLED draws them, on its 20×10 grid.
struct FaceThumbnail: View {
  let face: DeviceFace
  var body: some View {
    Canvas { ctx, size in
      let cell = min(size.width / 20, size.height / 10)
      let p = face.pixels
      for i in stride(from: 0, to: p.count - 4, by: 5) {
        let rect = CGRect(x: CGFloat(p[i]) * cell, y: CGFloat(p[i + 1]) * cell, width: cell, height: cell).insetBy(dx: cell * 0.1, dy: cell * 0.1)
        ctx.fill(Path(ellipseIn: rect), with: .color(Color(red: Double(p[i + 2]) / 255, green: Double(p[i + 3]) / 255, blue: Double(p[i + 4]) / 255)))
      }
    }
    .aspectRatio(2, contentMode: .fit)
    .padding(6)
    .background(.black, in: RoundedRectangle(cornerRadius: 8))
  }
}
