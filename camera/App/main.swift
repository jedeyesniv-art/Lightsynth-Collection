// Lightsynth Camera.app: installs (and removes) the camera extension it carries. It has to live in /Applications
// for macOS to accept the extension; the first install also needs your approval in System Settings.
import AppKit
import SystemExtensions

let kExtensionID = "io.github.lightsynth-collection.camera.extension"

final class Controller: NSObject, NSApplicationDelegate, OSSystemExtensionRequestDelegate {
  var window: NSWindow!
  let status = NSTextField(wrappingLabelWithString: "")
  var removing = false

  func applicationDidFinishLaunching(_ notification: Notification) {
    window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 520, height: 250),
                      styleMask: [.titled, .closable, .miniaturizable], backing: .buffered, defer: false)
    window.title = "Lightsynth Camera"
    let title = NSTextField(labelWithString: "Lightsynth Camera")
    title.font = .systemFont(ofSize: 22, weight: .semibold)
    let about = NSTextField(wrappingLabelWithString:
      "A camera for Zoom, FaceTime and other video apps that puts the Lightsynth Collection's Lightshow behind " +
      "you. Install it once, start the Lightshow, then pick \"Lightsynth Camera\" as the camera in your call " +
      "(and turn the app's own background effects off).")
    let install = NSButton(title: "Install Camera", target: self, action: #selector(Install))
    install.keyEquivalent = "\r"
    let remove = NSButton(title: "Remove Camera", target: self, action: #selector(Remove))
    let buttons = NSStackView(views: [install, remove])
    let stack = NSStackView(views: [title, about, buttons, status])
    stack.orientation = .vertical
    stack.alignment = .leading
    stack.spacing = 14
    stack.edgeInsets = NSEdgeInsets(top: 20, left: 20, bottom: 20, right: 20)
    stack.translatesAutoresizingMaskIntoConstraints = false
    window.contentView = NSView()
    window.contentView!.addSubview(stack)
    NSLayoutConstraint.activate([
      stack.leadingAnchor.constraint(equalTo: window.contentView!.leadingAnchor),
      stack.trailingAnchor.constraint(equalTo: window.contentView!.trailingAnchor),
      stack.topAnchor.constraint(equalTo: window.contentView!.topAnchor),
      about.widthAnchor.constraint(equalToConstant: 480),
      status.widthAnchor.constraint(equalToConstant: 480),
    ])
    window.center()
    window.makeKeyAndOrderFront(nil)
    NSApp.activate(ignoringOtherApps: true)
    if !Bundle.main.bundlePath.hasPrefix("/Applications/") {
      Say("Move Lightsynth Camera to the Applications folder first: macOS installs cameras only from there.")
    }
    if CommandLine.arguments.contains("--install") { Install() }
  }

  func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

  func Say(_ s: String) {
    status.stringValue = s
    FileHandle.standardError.write(("camera app: " + s + "\n").data(using: .utf8)!)
  }

  @objc func Install() {
    removing = false
    Say("Installing...")
    let r = OSSystemExtensionRequest.activationRequest(forExtensionWithIdentifier: kExtensionID, queue: .main)
    r.delegate = self
    OSSystemExtensionManager.shared.submitRequest(r)
  }

  @objc func Remove() {
    removing = true
    Say("Removing...")
    let r = OSSystemExtensionRequest.deactivationRequest(forExtensionWithIdentifier: kExtensionID, queue: .main)
    r.delegate = self
    OSSystemExtensionManager.shared.submitRequest(r)
  }

  func request(_ request: OSSystemExtensionRequest, actionForReplacingExtension existing: OSSystemExtensionProperties,
               withExtension ext: OSSystemExtensionProperties) -> OSSystemExtensionRequest.ReplacementAction {
    .replace
  }

  func requestNeedsUserApproval(_ request: OSSystemExtensionRequest) {
    Say("Approve it in System Settings > General > Login Items & Extensions > Camera Extensions " +
        "(\"Lightsynth Camera\"), then it's ready.")
  }

  func request(_ request: OSSystemExtensionRequest, didFinishWithResult result: OSSystemExtensionRequest.Result) {
    if removing {
      Say(result == .completed ? "Removed." : "Removed - restart the Mac to finish.")
    } else {
      Say(result == .completed ? "Installed. Start the Lightshow, then choose \"Lightsynth Camera\" in your call."
                               : "Installed - restart the Mac to finish.")
    }
  }

  func request(_ request: OSSystemExtensionRequest, didFailWithError error: Error) {
    Say("That didn't work: \(error.localizedDescription) (\((error as NSError).code))")
  }
}

let app = NSApplication.shared
let controller = Controller()
app.delegate = controller
app.setActivationPolicy(.regular)
app.run()
