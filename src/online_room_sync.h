#pragma once
#include <windows.h>

struct CtrlBlock;

// Non-AI online setup-code receiver module. The module owns room chat I/O and
// the accepted per-player table; the AI plugin only consumes that table later.
// Its test overlay is expected to be removed or folded into the AI GUI after
// the integration.
namespace roomsync {
constexpr int kPanelWidth = 620;
constexpr int kPanelHeight = 480;

// Starts the worker on the already-loaded game module. The UI panel thread is
// owned by the main plugin; DrawPanel is called from it.
void Start(CtrlBlock* ctrl, HINSTANCE self);
void Stop();
void DrawPanel(HDC dc, int width, int height);
} // namespace roomsync
