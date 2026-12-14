#pragma once

// New 3DS detection and hardware setup. Old 3DS runs too, with 16-bit textures (gfx/texconv).
namespace platform {

// Returns true on New 3DS hardware (or an emulator configured as one).
bool isNew3DS();

// Shows a message on both screens and waits for START (or HOME/close).
// Call after gfxInitDefault(); the caller then shuts down and returns from main().
void showOld3DSMessageAndWait();

// Enables the 804 MHz clock and L2 cache. Call once at startup on New 3DS.
void enableSpeedup();

} // namespace platform
