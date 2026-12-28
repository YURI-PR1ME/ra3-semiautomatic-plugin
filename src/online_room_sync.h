#pragma once
#include <windows.h>
#ifdef RA3_ONLINE_MERGE
#include "online_merge.h"
#endif

struct CtrlBlock;

// Owns the room chat and the settings panel. Only -OnlineMerge exposes a
// single-use settings snapshot to the AI module before TeamSetup.
namespace roomsync {
constexpr int kPanelWidth = 620;
#ifdef RA3_ONLINE_MERGE
constexpr int kPanelHeight = 300;
bool ShowRoom();
const char* Consume(merge1::Snapshot& snapshot);
#else
constexpr int kPanelHeight = 480;
#endif

// Starts the worker on the already-loaded game module. The UI panel thread is
// owned by the main plugin; DrawPanel is called from it.
void Start(CtrlBlock* ctrl, HINSTANCE self);
void Stop();
void DrawPanel(HDC dc, int width, int height);
} // namespace roomsync
