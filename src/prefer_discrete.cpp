// SPDX-License-Identifier: GPL-3.0-only
// Only the Windows performance executable exports these driver hints.
// The user's Windows Graphics Settings and driver policies take precedence.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
