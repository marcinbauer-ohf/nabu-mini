// Mac test harness: the same bridge, without the phone.
// DEVICE=nabu-amoled.local KEY=... HA_URL=https://... HA_TOKEN=... ./fake-ha
import Foundation

setvbuf(stdout, nil, _IOLBF, 0)  // keep output when the harness is killed
MainActor.assumeIsolated {
  let env = ProcessInfo.processInfo.environment
  let bridge = Bridge()
  bridge.deviceHost = env["DEVICE"] ?? "nabu-amoled.local"
  bridge.deviceKey = env["KEY"] ?? ""
  bridge.haURL = env["HA_URL"] ?? ""
  bridge.haToken = env["HA_TOKEN"] ?? ""
  bridge.start()
  // ACTION=display_face:happy runs one device action (with a single string argument) once connected.
  if let action = env["ACTION"] {
    let parts = action.split(separator: ":", maxSplits: 1).map(String.init)
    DispatchQueue.main.asyncAfter(deadline: .now() + 4) {
      MainActor.assumeIsolated {
        let arg = bridge.services[parts[0]]?.args.first?.0
        bridge.runAction(parts[0], parts.count > 1 && arg != nil ? [arg!: parts[1]] : [:])
        print("switches:", bridge.switches.map { "\($0.name)=\($0.on)" }.joined(separator: ", "))
        print("buttons:", bridge.buttons.map(\.name).joined(separator: ", "))
      }
    }
  }
  RunLoop.main.run()
}
