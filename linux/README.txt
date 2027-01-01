LIGHTSYNTH COLLECTION 2.1 - Linux port
Jeff Minter's light synthesizers, 1984 - 2010, each one playing along to whatever music the PC plays.

Start "Lightsynth Collection" from the applications menu, or lightsynth-collection in a terminal. Play some music
first. Arrow keys or a gamepad choose, Enter / A starts, Esc / Back opens the settings, H / X is a program's history,
M / Y its manual, F11 is fullscreen. In every program Esc opens its menu, which also
takes you back to the launcher. Where the original has an Esc key of its own: in Colourspace (a preset) it is the key
left of 1, in Trip-A-Tron (the Control Panel, leaving the editors) Shift + Esc.

Sound: the programs listen to the "monitor" of your default output (PipeWire or PulseAudio). To listen to another
source, such as a microphone: LIGHTSYNTH_AUDIO_INPUT=<name from "pactl list short sources"> lightsynth-collection

Settings, saves and logs: ~/.local/share/lightsynth-collection (next to the programs in a portable copy).

Graphics: Vulkan, for the CRT looks and VLM-2's high resolution. Without it the programs still run, plainer.

Neon needs dash.xex of the Xbox 360 "Blades" dashboard, version 2.0.1888, which you supply: drop it on the launcher's
window. Neon Rev, a Direct3D mod for a Windows game, is not in the Linux port.

Light synths flash and pulse: take care if you are sensitive to flashing light.

Source: https://github.com/jedeyesniv-art/Lightsynth-Collection
