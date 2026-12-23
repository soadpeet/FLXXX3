#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace mixxx::platform {

/// Windows: the share window of the system (mail, WhatsApp, ...) with one file. False if it
/// could not be opened. Call on the GUI thread; `window` is a HWND.
/// The system accepts the call also when no window appears (e.g. FLXXX3 is not in front): only
/// shareWindowAsked() tells that the window came up and took the file.
bool showShareWindow(void* window, const wchar_t* filePath, const wchar_t* title);
bool shareWindowAsked();

} // namespace mixxx::platform
