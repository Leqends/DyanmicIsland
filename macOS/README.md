# Dynamic Island for macOS

This is the native macOS target for Dynamic Island. It uses AppKit rather than the existing Win32/Direct2D implementation, so it remains compatible with macOS window management, Spaces, full-screen apps, Retina scaling, and the menu bar.

## Build and run

Requires macOS 13 or later and Xcode 15 or later:

```sh
cd macOS
swift build -c release
.build/release/DynamicIslandMac
```

To make a distributable `.app`, create an Xcode macOS App target and add `Sources/DynamicIslandMac` to it, or archive the Swift Package executable. The app is intentionally an accessory app: it has no Dock icon and is controlled from the menu bar.

The macOS implementation currently provides a native island on every connected display, menu-bar hide/show, persistent hide state, Now Playing metadata, and transport commands through `MPRemoteCommandCenter`. macOS may require the source media app to publish Now Playing information before metadata appears.
