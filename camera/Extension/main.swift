// The camera extension's process: macOS starts it (as its own user, sandboxed) once the extension is installed.
import CoreMediaIO
import Foundation

let providerSource = ProviderSource(clientQueue: nil)
CMIOExtensionProvider.startService(provider: providerSource.provider)
CFRunLoopRun()
