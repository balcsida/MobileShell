#pragma once
#include "pch.h"

// Keeps toast notifications at the top of the screen, below the status bar,
// like W10M does.
//
// Event driven: WinEvent hooks report when the toast window is shown or moved,
// so nothing runs while no toast is on screen.
//
// Not thread safe on purpose. Every method has to be called from the same
// thread, and that thread needs a message loop (the hooks deliver their events
// through it). In MobileShell that is the UI thread.
class NotificationMover
{
public:
	NotificationMover() = default;
	~NotificationMover();

	NotificationMover(const NotificationMover&) = delete;
	NotificationMover& operator=(const NotificationMover&) = delete;

	void SetEnabled(bool value);

	//Looks the toast window up again and puts it in place if needed. Cheap.
	//Safety net for the case where the process hosting the toasts was
	//restarted without any event we listen to.
	void Refresh();

private:
	static void CALLBACK OnWinEvent(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD eventThread, DWORD eventTime);
	static bool IsToastWindow(HWND hwnd);
	static void Reposition(HWND hwnd, bool force);

	void TrackProcess(DWORD processId);
	void Unhook();

	bool enabled = false;

	//System wide, but EVENT_OBJECT_SHOW only: finds the toast window when it appears
	HWINEVENTHOOK showHook = nullptr;

	//Show / move / uncloak, limited to the process that hosts the toast window
	HWINEVENTHOOK toastHook = nullptr;
	DWORD toastProcessId = 0;

	//WinEvent callbacks don't carry a context pointer
	static NotificationMover* instance;
};
