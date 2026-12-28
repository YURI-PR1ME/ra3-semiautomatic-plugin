#pragma once
// Shared non-activating button layer. Only the panel thread invokes this.
static LRESULT CALLBACK ButtonProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    using namespace commandbar;
    auto hitAt=[&] { return hit(short(LOWORD(lp)),short(HIWORD(lp))); };
    switch (msg) {
        case WM_NCHITTEST: {
            POINT p{short(LOWORD(lp)),short(HIWORD(lp))};
            ScreenToClient(hwnd,&p);
            return enabled() && hit(p.x,p.y) ? HTCLIENT : HTTRANSPARENT;
        }
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr,MAKEINTRESOURCEW(32649)));
            return TRUE;
        case WM_MOUSEMOVE: {
            const int item=hitAt();
            if (hover!=item) {
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
                TrackMouseEvent(&track); hover=item;
                InvalidateRect(g_panel,nullptr,FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            hover=0; InvalidateRect(g_panel,nullptr,FALSE); return 0;
        case WM_LBUTTONDOWN:
            if (enabled() && (down=hitAt())) {
                downSerial=g_ctrl->tick; SetCapture(hwnd); InvalidateRect(g_panel,nullptr,FALSE);
            }
            return 0;
        case WM_LBUTTONUP: {
            const int item=down;
            down=0;
            if (GetCapture()==hwnd) ReleaseCapture();
            if (item && item==hitAt()) submit(item,downSerial);
            InvalidateRect(g_panel,nullptr,FALSE); return 0;
        }
        case WM_CAPTURECHANGED:
            down=0; InvalidateRect(g_panel,nullptr,FALSE); return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
